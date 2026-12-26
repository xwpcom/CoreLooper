#include "stdafx.h"
#include "handler.h"
#include "timernode.h"
#include "timermanager.h"
#include "handlerinternaldata.h"
#include "looperinternaldata.h"
#include "message.inl"

using namespace std;

namespace Bear {
namespace Core
{
#define TAG "handlerData"

#ifdef _MSC_VER_DEBUG
//#define _TEST_TIMER_ID_REWIND	//测试timerId回绕
#endif

#ifdef _CONFIG_MONITOR_HANDLER
CriticalSection tagHandlerInternalData::gCSBaseHandler;
std::unordered_map<long*, long*> tagHandlerInternalData::gHandlers;
int tagHandlerInternalData::gRationalHandlerUpperLimit = 0;// 1000;
#endif

static CriticalSection gInternalDataCS;
//目前仅在如下场景用到:AddChildHelper，用来避免多个looper同时对同一handler调用AddChild引起竞争
//Get/SetObjectName,保证跨looper访问mObjectName的安全
//AddChild/GetObjectName/SetObjectName都不会被非常频繁的调用，所以不太可能是瓶颈

/*
XiongWanPing(qoder) 2026.12.17
M1:child注册表(mChildren)的键取号器。用进程内单调递增的token代替handler地址,
这样child销毁与重建即使落在同一块内存上,也不会互相误删。
*/
static std::atomic<long> gRegistryTokenSeq(0);

tagHandlerInternalData::tagHandlerInternalData(Handler* handler)
{
	//要等到Create()时才和looper绑定

	mHandler = handler;
	mRegistryToken = ++gRegistryTokenSeq;//M1:0留给"未分配",所以取号从1开始
	mPassive = true;
	mCreated = false;
	mBindPending = false;//跨线程AddChild排队期间才为true
	mOnCreateCalled = false;
	mDestroy = false;
	mDestroyMarkCalled = false;
	mOnDestroyCalled = false;
	mIsLooper = false;
	mMaybeLongBlock = false;
	mTimerIdRewind = false;

	//LogV(TAG,"%s,this=%p", __func__, this);
#ifdef _TEST_TIMER_ID_REWIND
	mNextTimerId = -2;//for test
#endif

	//LogV(TAG,"sizeof(tagHandlerInternalData)=%d", sizeof(tagHandlerInternalData));//192
}

//corelooper框架保证tagHandlerInternalData总是在handler的原生looper中析构(几乎是100%)

tagHandlerInternalData::~tagHandlerInternalData()
{
	//LogV(TAG,"%s,this=%p", __func__, this);

	if (!mIsLooper)
	{
		RemoveAllTimer();
	}

	if (mParent)
	{
		//M1:传token而不是mHandler,此处~Handler往往已经跑过,mHandler可能为null
		mParent->mInternalData->RemoveChildWeakRef(mRegistryToken);
	}
}

//规定0是无效timerId
//其他数值都是有效的,包括负数
long tagHandlerInternalData::NextTimerId()
{
	//ASSERT(IsMyselfThread());

	if (!mTimerMap || mTimerMap->size() == 0)
	{
#ifdef _TEST_TIMER_ID_REWIND
		if (!mTimerMap)
		{
			mTimerMap = make_shared<std::map<long, shared_ptr<tagTimerNode>>>();
		}
#else
		mTimerIdRewind = false;
		mNextTimerId = 0;
		return ++mNextTimerId;
#endif
	}

	//检查是否能复用timer id
	if (mNextTimerId != 0)
	{
		auto iter = mTimerMap->find(mNextTimerId);
		if (iter == mTimerMap->end())
		{
			return mNextTimerId;
		}
	}

	auto id = ++mNextTimerId;
	if (id == 0)
	{
		mTimerIdRewind = true;
		++mNextTimerId;
	}

	//考虑mNextTimerId回绕的情况
	if (!mTimerIdRewind)
	{
		return id;
	}

	while (1)
	{
		auto iter = mTimerMap->find(mNextTimerId);
		if (iter == mTimerMap->end())
		{
			return mNextTimerId;
		}

		++mNextTimerId;
	}

	ASSERT(FALSE);
	return -1;
}

void tagHandlerInternalData::RemoveAllTimer()
{
	auto& timerMap = mTimerMap;
	if (timerMap)
	{
		for (auto iter = timerMap->begin(); iter != timerMap->end();)
		{
			auto info = (*iter).second;
			int id = (int)info->mTimerId;
			//timerId<0为内部特殊timer,不要清除，目前timerId=-1表示looper定时检测是否能退出timer
			if (id >= 0)
			{
				info->mTimerManager->RemoveTimer(info.get());

				auto iterSave = iter++;
				timerMap->erase(iterSave);
			}
			else
			{
				++iter;
			}
			//info->mSlot->RemoveNode(&info->mNode);
		}

		if (timerMap->size() == 0)
		{
			timerMap = nullptr;
		}
	}
}

long tagHandlerInternalData::GetLiveChildrenCount()
{
	int count = 0;

	for (auto iter = mChildren.begin(); iter != mChildren.end();)
	{
		auto child = iter->second.lock();
		if (child)
		{
			++iter;
			++count;
		}
		else
		{
			auto iterSave = iter;
			++iter;
			mChildren.erase(iterSave);
		}
	}

	return count;
}

int tagHandlerInternalData::AddChildHelper(weak_ptr<Handler> wpChild, string name)
{
	ASSERT(mHandler->IsMyselfThread());

	auto child = wpChild.lock();
	if (!child)
	{
		return -1;
	}

	bool callCreate = false;
	bool callDestroy = false;

	{
		//要考虑各种极端情况,
		//比如用户故意把handler添加到不同的looper中,下面的代码会出现竞争,所以要做同步

		AutoLock lock(&gInternalDataCS);

		if (child->mInternalData->mParent || (!child->IsLooper() && child->IsCreated()))
		{
			if (child->mInternalData->mParent)
			{
				LogW(TAG,"child->mInternalData->mParent is NOT null");
			}

			if (child->IsCreated())
			{
				LogW(TAG,"child is already created");
			}

			LogW(TAG,"%s fail", __func__);
			//ASSERT(FALSE);
			/*
			XiongWanPing(qoder) 2026.12.24
			注册被拒,child不会收到BM_CREATE,把Handler::AddChild提前打开的消息通道收回,
			免得它往后一直以为自己挂在这个looper上(只有跨线程AddChild会置这个标志)。
			这里已持有gInternalDataCS,不能再进UndoPreBind(非递归锁),所以照它的写法就地还原。
			*/
			if (child->mInternalData->mBindPending)
			{
				child->mInternalData->mBindPending = false;
				child->mThreadId = 0;
				child->mInternalData->SetLooper(nullptr);
			}
			return -1;
		}

		if (!mHandler->IsLooper() && !child->IsLooper())
		{
			//子handler必须和parent handler位于同一looper
			/*
			if (mHandler->GetThreadId() != child->GetThreadId())
			{
				LogW(TAG,"%s fail,handler must be in the same looper as parent handler", __func__);
				return -1;
			}
			*/
		}

		if (!name.empty())
		{
			child->SetObjectName(name);
		}

		auto iter = mChildren.find(child->mInternalData->mRegistryToken);
		if (iter != mChildren.end())
		{
			//改用token做键之后,只有"同一个child被重复AddChild"才会走到这里;
			//原来的地址键会把"析构后同地址重建"也误判成重复,现已不可能
			//ASSERT(FALSE);
			//return -1;
		}

		if (mHandler->IsLooper())
		{
			//子looper挂到父looper时，如果没有设定exit event,则自动设定owner looper
			auto parentLooper = dynamic_pointer_cast<Looper>(mHandler->shared_from_this());
			if (parentLooper)
			{
				auto looper = dynamic_pointer_cast<Looper>(child);
				if (looper && !looper->GetExitEvent())
				{
					if (!looper->GetOwnerLooper())
					{
						looper->SetOwnerLooper(parentLooper);
					}
				}
			}

		}

		if (!child->IsLooper())
		{
			//考虑跨looper创建普通handler
			auto parentLooper = dynamic_pointer_cast<Looper>(Looper::CurrentLooper()->shared_from_this());
			child->mThreadId = mHandler->mThreadId;
			child->mInternalData->SetLooper(parentLooper);

			if (!parentLooper)
			{
				LogW(TAG,"parentLooper is null");
			}
		}

		child->mInternalData->mParent = mHandler->shared_from_this();
		mChildren[child->mInternalData->mRegistryToken] = wpChild;

		if (child->mInternalData->mPassive)
		{
			child->mInternalData->mSelfRef = child->shared_from_this();//被动对象引用自己来保活,will be clear on BM_DESTROY
		}
		
		//适时触发初始化

		if (!child->mInternalData->mCreated && !child->IsLooper())
		{
			callCreate = true;
		}

		//parent已销毁时，马上销毁child
		if (mDestroy)
		{
			callDestroy = true;
		}
	}

	auto ret = -1;
	//注意:callCreate和callDestroy同时为true时不要抵消，要按正常流程走完

	if (callCreate)
	{
		ret = (int)child->sendMessage(BM_CREATE);
	}
	
	if (callDestroy)
	{
		child->Destroy();
	}

	return ret;
}

shared_ptr<Handler> tagHandlerInternalData::FindObject_Impl(const string& url)
{
	ASSERT(mHandler->IsMyselfThread());

	bool directChild = false;
	{
		//只缓存直接child
		auto pos = url.find('/');
		if (pos == string::npos)
		{
			directChild = true;

			if (mCacheChilds)
			{
				auto it = mCacheChilds->find(url);
				if (it != mCacheChilds->end())
				{
					auto obj=it->second.lock();
					if (obj && obj->GetObjectName() == url)
					{
						return obj;
					}
				}
			}
		}
	}

	string item;
	shared_ptr<Handler> obj;
	TextSeparator demux(url.c_str(), "/");
	int level = 0;
	while (1)
	{
		int ret = demux.GetNext(item);
		if (ret)
		{
			break;
		}
		++level;

		if (!obj)
		{
			obj = mHandler->shared_from_this();
		}
		/*
		http://127.0.0.1/proc.xml?url=IotServer[SW.00168FXP]
		*/

		auto pos1 = item.find('[');
		if (pos1 != string::npos)
		{
			auto pos2 = item.find(']',pos1);
			if (pos2 != string::npos)
			{
				auto name = item.substr(0, pos1);
				auto key = item.substr(pos1+1, pos2 - pos1-1);
				
				auto root=obj->GetChild(name, nullptr);
				if (!root)
				{
					bool dump = true;
#ifdef _CONFIG_HI3516
					if (name == "McuManager")
					{
						dump = false;
					}
#endif
					if (dump)
					{
						LogV(TAG, "no find [%s]", name.c_str());
					}

					return nullptr;
				}

				/*
				XiongWanPing(qoder) 2026.12.17
				原来这里调root->mapChild(key):基类为"极少数子类要自定义键→child的解析"专门开了个虚函数,
				而"在某对象之下按一段url继续找"本来就是FindObject的语义,不必再开第二个口子。
				所以改成root->FindObject(key),基类删掉mapChild,自定义解析由子类覆写FindObject完成。
				注意方括号里的键的语义由子类决定(IotServer用的是设备uid,不是设备token)。
				*/
				auto child = root->FindObject(key);
				if (!child)
				{
					LogV(TAG, "no find [%s]", item.c_str());
					return nullptr;
				}

				obj = child;
				continue;
			}
		}

		auto child = obj->GetChild(item, nullptr);
		if (!child)
		{
			LogV(TAG,"no find [%s]", item.c_str());
			return nullptr;
		}

		obj = child;
	}

	if (directChild && obj)
	{
		if (!mCacheChilds)
		{
			mCacheChilds = make_shared<unordered_map<string, weak_ptr<Handler>>>();
		}

		(*mCacheChilds)[url] = obj;
	}

	return obj;
}

shared_ptr<Handler> tagHandlerInternalData::GetChild_Impl(LONG_PTR id)
{
	//ASSERT(id);
	ASSERT(mHandler->IsMyselfThread());

	for (auto& iter:mChildren)
	{
		auto item = iter.second.lock();
		if (item && item->GetId() == id)
		{
			return item;
		}
	}

	return nullptr;
}

long tagHandlerInternalData::GetChildCount()const
{
	return (long)mChildren.size();
}

void tagHandlerInternalData::RemoveChildWeakRef(long token)
{
	if (!token)
	{
		return;
	}

	if (mHandler->IsMyselfThread())
	{
		RemoveChildWeakRef_Impl(token);
	}
	else
	{
		/* M1:跨线程只传token,不再把正在析构的对象指针投进别人的队列 */
		/*
		XiongWanPing(qoder) 2026.12.24
		和BM_CHILD_DTOR同一件事,也改异步:只带token,没有返回值可等。
		父侧队列已经停了就丢一条,后果只是mChildren里多留一条已失效的weak_ptr,
		而RemoveChildWeakRef_Impl本来就把"找不到"当正常情况,遍历侧也是用lock()判活的。
		*/
		mHandler->postMessage(BM_REMOVE_CHILD_WEAKREF, (WPARAM)token);
	}
}

void tagHandlerInternalData::RemoveChildWeakRef_Impl(long token)
{
	ASSERT(mHandler->IsMyselfThread());

	if (!token)
	{
		return;
	}

	auto iter = mChildren.find(token);
	if (iter != mChildren.end())
	{
		mChildren.erase(iter);

		//OnChildDetach();
	}
	else
	{
		/*
		XiongWanPing(qoder) 2026.12.17
		找不到是正常情况:child销毁时~Handler的BM_CHILD_DTOR和~tagHandlerInternalData的
		本接口是两条并行的清理路径,谁先到都行。原来这里ASSERT(FALSE)没触发,
		是因为~Handler先把mHandler置空,本接口拿到的是null而提前返回。
		*/
	}
}

//注意:SetTimer/SetTimerEx/KillTimer在Handler和Looper的实现是不同的，所以这里要区分

long tagHandlerInternalData::SetTimerEx(UINT interval, shared_ptr<tagTimerExtraInfo> info)
{
	if (mHandler->IsLooper())
	{
		auto obj = (LooperImpl *)(mHandler);
		return obj->SetTimerEx(mHandler, interval, info);
	}

	auto looper = GetLooper();
	if (looper)
	{
		if (!mTimerManager)
		{
			auto obj = dynamic_cast<LooperImpl*>(looper.get());
			if (!obj)
			{
				LogW(TAG,"Fail %s due to looper is NOT a LooperImpl", __func__);
				return 0;
			}
			mTimerManager = obj->GetTimerManager();
		}

		return looper->SetTimerEx(mHandler, interval, info);
	}

	LogW(TAG,"Fail %s due to mLooper is null", __func__);
	return 0;
}

long tagHandlerInternalData::SetTimer(UINT interval)
{
	if (mHandler->IsLooper())
	{
		auto obj = (LooperImpl *)(mHandler);
		return obj->SetTimer(mHandler, interval);
	}

	auto looper = GetLooper();
	if (looper)
	{
		if (!mTimerManager)
		{
			auto obj = dynamic_cast<LooperImpl*>(looper.get());
			if (!obj)
			{
				LogW(TAG,"Fail %s due to looper is NOT a LooperImpl", __func__);
				return 0;
			}
			mTimerManager = obj->GetTimerManager();
		}

		return looper->SetTimer(mHandler, interval);
	}

	LogW(TAG,"Fail %s due to mLooper is null", __func__);
	return 0;
}

void tagHandlerInternalData::KillTimer(long& timerId)
{
	if (mHandler->IsLooper())
	{
		auto obj = (LooperImpl *)(mHandler);
		obj->KillTimer(mHandler, timerId);
		return;
	}

	auto looper = GetLooper();
	if (!looper)
	{
		return;
	}

	looper->KillTimer(mHandler, timerId);
}

/*
XiongWanPing(qoder) 2026.12.17
mLooper由Create/AddChild线程写、由任意调用线程读,shared_ptr的并发读写不是原子的,
所以取用时加锁拿副本,副本在调用期间保证looper对象有效(R-13)。
*/
shared_ptr<Looper> tagHandlerInternalData::GetLooper()const
{
	AutoLock lock(&mLooperCS);
	return mLooper;
}

void tagHandlerInternalData::SetLooper(shared_ptr<Looper> looper)
{
	AutoLock lock(&mLooperCS);
	mLooper = looper;
}

/*
XiongWanPing(qoder) 2026.12.24
跨线程AddChild的"先绑定,后注册",让AddChild之后紧接着的post/send照旧可用(见Handler::AddChild)。
锁序固定为gInternalDataCS -> mLooperCS,和AddChildHelper里的绑定一致,反过来不行。
*/
bool tagHandlerInternalData::TryPreBind(shared_ptr<Looper> parentLooper, DWORD threadId)
{
	if (!parentLooper)
	{
		return false;
	}

	AutoLock lock(&gInternalDataCS);
	if (mIsLooper || mCreated || mBindPending || mHandler->mThreadId || mLooper)
	{
		//不是全新的普通child,归属交给AddChildHelper判断,这里不碰
		return false;
	}

	mHandler->mThreadId = threadId;
	SetLooper(parentLooper);
	mBindPending = true;
	return true;
}

void tagHandlerInternalData::UndoPreBind()
{
	AutoLock lock(&gInternalDataCS);
	if (!mBindPending)
	{
		//这段绑定不是本次AddChild留下的,不动别人的状态
		return;
	}

	mBindPending = false;
	mHandler->mThreadId = 0;
	SetLooper(nullptr);
}

string tagHandlerInternalData::GetName()const
{
	string name;
	name.reserve(64);//should be enough for most case
	{
		AutoLock lock(&gInternalDataCS);
		name = mObjectName;
	}

	return name;
}

void tagHandlerInternalData::SetName(const string& name)
{
	auto str = name;
	
	//std move speed up
	AutoLock lock(&gInternalDataCS);
	mObjectName= std::move(str);
}

void tagHandlerInternalData::Dump(int level, bool includingChild)
{
	//#ifdef _DEBUG
	string indent;
	for (int i = 0; i < level; ++i)
	{
		indent += StringTool::Format("    ");
	}

	if (includingChild && mChildren.size()>0)
	{
		/*
		XiongWanPing(qoder) 2026.12.17
		M4:循环体里会postMessage(BM_DUMP)并递归调用其它handler的Dump(),而框架允许重入,
		期间本容器完全可能被增删(unordered_map重排会使iter失效),所以先抄出"键"再逐个处理。
		这里刻意不收集shared_ptr副本:那会把child的最后一个引用压到本层递归结束才释放,
		子looper会在非自己的线程上析构(实测c0000005),保持每次迭代结束即释放的原语义。
		*/
		std::vector<long> tokens;
		for (auto& iter : mChildren)
		{
			tokens.push_back(iter.first);
		}

		LogV(TAG,"%s%s#begin", indent.c_str(), mHandler->GetObjectName().c_str());
		for (auto token:tokens)
		{
			auto iter = mChildren.find(token);
			if (iter == mChildren.end())
			{
				continue;
			}

			auto child = iter->second.lock();
			if (!child)
			{
				mChildren.erase(iter);
				continue;
			}

			if (child->IsLooper())
			{
				if (!child->MaybeLongBlock())
				{
					auto looper = dynamic_pointer_cast<Looper>(child);
					looper->postMessage(BM_DUMP, (WPARAM)(long)(level + 1),(LPARAM)includingChild);
				}
			}
			else
			{
				child->mInternalData->Dump(level + 1);
			}
		}
		LogV(TAG,"%s%s#end", indent.c_str(), mHandler->GetObjectName().c_str());
	}
	else
	{
		string extraInfo;
		if (mIsLooper)
		{
			auto looper = dynamic_pointer_cast<LooperImpl>(mHandler->shared_from_this());
			if (looper)
			{
				if (looper->mLooperInternalData->mAttachThread)
				{
					extraInfo += ",AttachThread.Looper";
				}
			}
		}

		LogV(TAG,"%s%s,this=0x%08x,token=%ld,url=[%s]%s", indent.c_str(), mHandler->GetObjectName().c_str(), this, mRegistryToken, mHandler->GetUrl().c_str(), extraInfo.c_str());
	}
	//#endif
}

#ifdef _CONFIG_MONITOR_HANDLER
void tagHandlerInternalData::DumpAll()
{
	AutoLock lock(&gCSBaseHandler);
	if (gHandlers.empty())
	{
		LogV(TAG,"%s# is empty", __func__);
	}
	else
	{
		LogW(TAG,"%s#begin,", __func__);
		for (auto& iter :gHandlers)
		{
			Handler *obj = (Handler *)iter.second;
			if (obj)
			{
				bool includingChild = false;
				obj->mInternalData->Dump(0,includingChild);
			}
		}
		LogW(TAG, "%s#end", __func__);
	}
}

struct tagItem
{
	string name;
	int count = 0;
	ULONGLONG bytes = 0;
};

static bool
handler_compareCount(tagItem& item1, tagItem& item2)
{
	return item1.count > item2.count;
}
static bool
handler_compareBytes(tagItem& item1, tagItem& item2)
{
	return item1.bytes > item2.bytes;
}

int tagHandlerInternalData::fetchHandlerInfo(JsonObject& json)
{
#ifdef _MSC_VER
	AutoLock lock(&gCSBaseHandler);

	map<string, tagItem> handlerCounts;//统计相同name的个数
	for (auto& iter : gHandlers)
	{
		Handler* obj = (Handler*)iter.second;
		if (obj)
		{
			auto bytes = obj->memoryUsed();

			auto name = obj->GetObjectName();
			auto& item = handlerCounts[name];
			item.name = name;
			item.count++;
			item.bytes += bytes;
		}
	}

	vector <tagItem> items;
	items.reserve(handlerCounts.size());
	for (auto& item : handlerCounts)
	{
		items.emplace_back(tagItem{ item.first,item.second.count,item.second.bytes });
	}
	
	{
		sort(items.begin(), items.end(), handler_compareCount);

		auto& jItems = json.createNestedArray("itemCounts");
		for (auto& item : items)
		{
			auto& jItem = jItems.createNestedObject();
			jItem["name"] = item.name;
			jItem["count"] = item.count;
		}
	}
	{
		sort(items.begin(), items.end(), handler_compareBytes);

		auto& jItems = json.createNestedArray("itemBytes");
		for (auto& item : items)
		{
			auto& jItem = jItems.createNestedObject();
			jItem["name"] = item.name;
			jItem["bytes"] = item.bytes;
		}
	}
#endif

	return 0;
}

//返回handler总数
//如果count持续上升，超过合理范围，说明有handler泄漏
int tagHandlerInternalData::GetHandlerCount()
{
	AutoLock lock(&gCSBaseHandler);
	return (int)gHandlers.size();
}

void tagHandlerInternalData::SetRationalHandlerUpperLimit(int count)
{
	gRationalHandlerUpperLimit = count;
}
#endif

//gc时如果没能成功析构Handler,可能多次调用本接口
//可用来检测不能及时析构的Handler
void tagHandlerInternalData::OnPrepareDestructor()
{
	auto tickNow = ShellTool::GetTickCount64();

	auto seconds = (tickNow - mTickDestroy) / 1000;
	if (seconds >= 10)
	{
		LogW(TAG,"%s is still alive for %lld seconds after called Destroy()",GetName().c_str(), seconds);
	}
}

}
}
