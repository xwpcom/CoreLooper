#include "stdafx.h"
#include "looper/handler.h"
#include "looper/looper.h"
#include "looper/looperimpl.h"
#include "string/textseparator.h"
#include "timermanager.h"
#include "timernode.h"
#include "asynctask.h"
#include "base/stringtool.h"
#include "timerextrainfo.h"
#include "message.inl"
#include "handlerinternaldata.h"
#include "thread/event.h"//Destroy有界等待用跨平台Event,win32原生API会挡死linux交叉编译

#ifdef _CONFIG_HANDLER_PROC

#include "file/inifile.h"
#include "message.inl"
#include "handlerinternaldata.h"

#ifdef _CONFIG_ANDROID
extern "C"
{
#include <android/log.h>

}
#endif
#endif

#ifdef _MSC_VER_DEBUG
#define new DEBUG_NEW
#endif

#ifdef _CONFIG_ANDROID
extern "C"
{
#include <android/log.h>
}
#endif

using namespace std;

namespace Bear {
namespace Core
{
using namespace FileSystem;

#define TAG "Handler"

struct tagFindObjectInfo
{
	shared_ptr<Handler> mHandler;
};

struct tagCancelRunnable
{
	shared_ptr<Handler>				mHandler;
	shared_ptr<Runnable>			mRunnable;
};

/*
XiongWanPing(qoder) 2026.12.24
跨线程注册用的信封。原来BM_ADD_CHILD传的是发送方栈上weak_ptr的地址,只有"同步等到派发完"
才能保证那块内存有效;改成异步投递之后必须让信封自己持有child,
否则消息还排在队列里child就可能已经析构。mSelfRef的用法同tagDelayedRunnable。
*/
struct tagAddChild
{
	shared_ptr<tagAddChild>			mSelfRef;
	shared_ptr<Handler>				mChild;
	string mName;
};

Handler::Handler()
{
	mInternalData = make_shared<tagHandlerInternalData>(this);
#ifdef _DEBUG
	SetObjectName("Handler");
#endif

	//在没有调用Create绑定到looper之前，认为Handler是自由的,threadId为0
	mThreadId = 0;

#ifdef _CONFIG_MONITOR_HANDLER
	{
		AutoLock lock(&tagHandlerInternalData::gCSBaseHandler);
		tagHandlerInternalData::gHandlers[(long*)this] = (long*)this;

		int nc = (int)tagHandlerInternalData::gHandlers.size();
		auto& limit = tagHandlerInternalData::gRationalHandlerUpperLimit;
		if (limit && nc > limit)
		{
			LogW(TAG,"create Handler(0x%p) out of limit,count=%d,limit=%d", this, nc, limit);
		}
	}
#endif
}

Handler::~Handler()
{
	mInternalData->mHandler = nullptr;

	if (mInternalData->mTickDestroy)
	{
		auto tick = ShellTool::GetTickCount64() - mInternalData->mTickDestroy;
		if (tick > 50)
		{
			LogV(TAG,"%s(%s),this=%p,destroy tick=%lld", __func__, GetObjectName().c_str(), this, tick);
		}
	}

#ifdef _CONFIG_MONITOR_HANDLER
	{
		AutoLock lock(&tagHandlerInternalData::gCSBaseHandler);
		auto iter = tagHandlerInternalData::gHandlers.find((long*)this);
		if (iter != tagHandlerInternalData::gHandlers.end())
		{
			tagHandlerInternalData::gHandlers.erase(iter);
		}
	}
#endif

	{
		auto parent = mInternalData->mParent;
		if (parent)
		{
			/* M1:带token而不是this,parent侧不需要也不应该解引用本对象 */
			/*
			XiongWanPing(qoder) 2026.12.24
			改异步投递:消息只带一个long token,parent侧解不出任何本对象信息,晚一点处理没有正确性差别;
			RemoveChildWeakRef_Impl里"找不到是正常情况"也说明这条本来就允许丢。
			原来的同步等在win32线程上释放一个主looper的child时就会冻住界面(而且等的是一个没有返回值的动作)。
			*/
			parent->postMessage(BM_CHILD_DTOR,(WPARAM)mInternalData->mRegistryToken);
		}
	}
}

LRESULT Handler::sendMessage(UINT msg, WPARAM wp, LPARAM lp)
{
	if (!IsMessageChannelReady() && msg!=BM_CREATE)
	{
		LogW(TAG, "fail sendMessage,need call Create()");
		return 0;
	}

	/*
	XiongWanPing(qoder) 2026.12.17
	mLooper可能被别的线程改写(跨looper AddChild),裸读shared_ptr是数据竞争;
	取一份本地副本再调用,副本同时保证调用期间looper对象有效(R-13)。
	*/
	auto looper = mInternalData->GetLooper();
	if (!looper)
	{
		LogW(TAG,"mInternalData->mLooper is null,msg=%d,name=%s", msg,GetObjectName().c_str());
		return 0;
	}

	return looper->sendMessage(shared_from_this(),msg,wp,lp);
}

LRESULT Handler::sendMessage(shared_ptr<Message> obj)
{
	if (!obj)
	{
		return 0;
	}

	return sendMessage(BM_MESSAGE, (WPARAM)&obj);
}

LRESULT Handler::postMessage(shared_ptr<Message> obj)
{
	if (!IsMessageChannelReady() || !obj)
	{
		LogW(TAG, "fail %s,created=%d,pending=%d", __func__, (int)IsCreated(), (int)mInternalData->mBindPending);
		return 0;
	}

	auto info = make_shared<tagSelfRef>();
	info->mSelfRef = info;
	info->mObject = obj;
	auto ret = postMessage(BM_POST_MESSAGE, (WPARAM)info.get());
	if (ret)
	{
		info->mSelfRef = nullptr;
	}
	return ret;
}

/*
框架保证TaskEntry执行时handler是有效的
析构handler之前会取消所有未决的TaskEntry

比如:
post([&]() {
	//运行到此时handler保证有效
	},100);

*/
void Handler::post(TaskEntry t, UINT ms)
{
	//LogV(TAG, "%s", __func__);

	auto obj = make_shared<TaskRunnable>();
	obj->mTask = t;
	this->postDelayedRunnable(obj, ms);
}


LRESULT Handler::sendRunnable(const std::function<void()>& fn)
{
	if (IsMyselfThread())
	{
		fn();
		return 0;
	}

	return sendMessage(BM_SEND_RUNNABLE_FUNCTIONAL, (WPARAM)&fn);
}

LRESULT Handler::sendRunnable(shared_ptr<Runnable> obj)
{
	if (!obj)
	{
		return 0;
	}

	if (IsMyselfThread())
	{
		obj->Run();
		return 0;
	}

	auto info = make_shared<tagDelayedRunnable>();
	info->mHandler = shared_from_this();
	info->mRunnable = obj;
	info->mSelfRef = info;
	return sendMessage(BM_POST_RUNNABLE, (WPARAM)info.get());
}

LRESULT Handler::postMessage(UINT msg, WPARAM wp, LPARAM lp)
{
	/*
	XiongWanPing(qoder) 2026.12.17
	返回值约定与Looper::postMessage一致:0=已入队,非0=未入队。
	handler还没Create或还没绑定looper时消息必然不会派发,原来返回0,
	调用方(如PostDispose)按"已入队"放手自己持有的引用,于是对象静默消失或泄漏(R-10/R-40)。
	*/
	if (!IsMessageChannelReady())
	{
		LogW(TAG, "fail postMessage,need call Create(),msg=%d,name=%s", msg, GetObjectName().c_str());
		return -3;
	}

	auto looper = mInternalData->GetLooper();//见Handler::sendMessage,跨线程读取要拿副本(R-13)
	if (!looper)
	{
		LogW(TAG, "mInternalData->mLooper is null");
		return -4;
	}

	return looper->postMessage(shared_from_this(), msg, wp, lp);
}

//由所属looper调用
LRESULT Handler::OnMessage(UINT msg, WPARAM wp, LPARAM lp)
{
	if (msg < BM_NULL)
	{
		auto iter = mInternalData->mMessageEntries.find(msg);
		if (iter != mInternalData->mMessageEntries.end())
		{
			return (this->*(iter->second))(wp, lp);
		}

		return 0;
	}

	switch ((unsigned long)msg)
	{
	case BM_NULL:
	{
		return 0;
	}
	case BM_CREATE:
	{
		if (IsCreated())
		{
			LogV(TAG,"skip double BM_CREATE");
		}
		else
		{
			beforeCreate();
			mInternalData->mCreated = true;
			/* XiongWanPing(qoder) 2026.12.24 注册已落地,消息通道不再依赖"排队中"这层放行(先置mCreated再清,中间没有空窗) */
			mInternalData->mBindPending = false;
			OnCreate();
			if (!mInternalData->mOnCreateCalled)
			{
				LogW(TAG,"%s,Handler::OnCreate() is NOT called,make sure __super::OnCreate() is called.", GetObjectName().c_str());
				ASSERT(FALSE);
			}
			afterCreate();
		}

		return 0;
	}
	case BM_DESTROY:
	{
		if (!mInternalData->mDestroyMarkCalled)
		{
			mInternalData->mDestroyMarkCalled = true;
			OnDestroy();

			//当用户忘记调用基类OnDestroy()时给出提醒
			if (!mInternalData->mOnDestroyCalled)
			{
				LogW(TAG,"%s,Handler::OnDestroy() is NOT called,make sure __super::OnDestroy() is called.",GetObjectName().c_str());
				ASSERT(FALSE);
			}
		}
		return 0;
	}

	/*
	2023.02.02增加,在child handler析构时主动删除mChildren中的weak_ptr
	原因:
	理想情况下BigObject占用的内存在最后一个shared_ptr失效时释放
	控制块在weak_ptr失效时释放

	现在用make_shared时控制块和BigObject是一起分配的，
	当shared_ptr失效时，只调用了BigObject的析构
	当weak_ptr失效时才释放了控制块和BigObject占用的内存
	//*/
	case BM_CHILD_DTOR:
	{
		/* M1:wp是child的注册token而不是对象地址,消息里不再携带任何指针 */
		long token = (long)wp;
		mInternalData->RemoveChildWeakRef_Impl(token);
		return 0;
	}
	case BM_DUMP:
	{
		mInternalData->Dump((int)(long)wp, (bool)lp);
		return 0;
	}
	case BM_DUMP_ALL:
	{
		mInternalData->DumpAll();
		return 0;
	}
	case BM_ADD_CHILD:
	{
		/*
		XiongWanPing(qoder) 2026.12.24
		信封由发送方make_shared保活,派发完放手(同BM_POST_RUNNABLE)。
		放手放在AddChildHelper之后:child若此刻是最后一个引用,析构会往回投BM_CHILD_DTOR,
		那时注册已经写进mChildren,删除只是把刚写进去的那条摘掉,顺序是安全的。
		*/
		auto info = (tagAddChild*)wp;
		auto ret = mInternalData->AddChildHelper(info->mChild, info->mName);
		info->mSelfRef = nullptr;
		return ret;
	}
	case BM_FIND_OBJECT:
	{
		tagFindObjectInfo &info = *(tagFindObjectInfo*)wp;
		string& url = *(string*)lp;
		/*
		XiongWanPing(qoder) 2026.12.17
		原来这里直接调FindObject_Impl,绕过了virtual FindObject:子类即使覆写了FindObject,
		跨线程查找时也会静默失效(本线程路径生效、跨线程路径不生效,行为不一致)。
		现在走FindObject:此刻就在本对象线程上,FindObject内部会判定IsMyselfThread再调FindObject_Impl,
		不会递归;覆写点则只此一处,不会再出现两条不一致的解析入口。
		*/
		info.mHandler = FindObject(url);
		return 0;
	}
	case BM_GET_CHILD:
	{
		tagFindObjectInfo &info = *(tagFindObjectInfo*)wp;
		LONG_PTR id = (LONG_PTR)lp;
		info.mHandler = mInternalData->GetChild_Impl(id);
		return 0;
	}
	
	case BM_PRE_EXECUTE:
	{
		auto obj = dynamic_pointer_cast<AsyncTask>(shared_from_this());
		if (obj)
		{
			obj->OnPreExecute();
		}
		return 0;
	}
	case BM_POST_EXECUTE:
	{
		auto obj = dynamic_pointer_cast<AsyncTask>(shared_from_this());
		if (obj)
		{
			obj->OnPostExecute();
		}
		return 0;
	}
	case BM_REMOVE_CHILD_WEAKREF:
	{
		/* M1:wp是token,发送方是正在析构的child,这里绝不能再解引用它 */
		long token = (long)wp;
		mInternalData->RemoveChildWeakRef_Impl(token);
		return 0;
	}
	case BM_POST_RUNNABLE:
	{
		auto info = (tagDelayedRunnable*)wp;
		if (info->mDelayedMS == 0)
		{
			info->mRunnable->Run();
		}
		else
		{
			auto infoEx = make_shared<tagTimerExtraInfo>();
			infoEx->mRunnable = info->mRunnable;
			mInternalData->SetTimerEx(info->mDelayedMS, infoEx);
		}
		info->mSelfRef = nullptr;
		return 0;
	}
	case BM_CANCEL_RUNNABLE:
	{
		auto info = (tagCancelRunnable*)wp;
		{
			Looper::CurrentLooper()->CancelRunnableInQueue(info->mHandler, info->mRunnable);

			auto& timerMap = mInternalData->mTimerMap;
			if (timerMap)
			{
				vector<long> timerIds;
				for (auto iter = timerMap->begin(); iter != timerMap->end(); ++iter)
				{
					auto item = iter->second->mExtraInfo;
					if (item && item->mRunnable == info->mRunnable)
					{
						timerIds.push_back(iter->first);
					}
				}

				for (auto iter = timerIds.begin(); iter != timerIds.end(); ++iter)
				{
					//LogW(TAG,"cancel runnable,id=%d",*iter);
					KillTimer(*iter);
				}
			}
		}

		return 0;
	}
	case BM_SEND_RUNNABLE_FUNCTIONAL:
	{
		auto pfn = (std::function<void()>*)wp;
		(*pfn)();

		return 0;
	}
	case BM_MESSAGE:
	{
		auto& obj = *(shared_ptr<Message>*)wp;
		HandleMessage(obj);
		return 0;
	}
	case BM_POST_MESSAGE:
	{
		auto p = (tagSelfRef*)wp;
		auto obj=p->mSelfRef;
		p->mSelfRef = nullptr;

		auto msg = dynamic_pointer_cast<Message>(obj->mObject);
		HandleMessage(msg);
		return 0;
	}
#ifdef _CONFIG_HANDLER_PROC
	case BM_DUMP_PROC_DATA:
	{
		string* xml = (string*)wp;
		if (xml)
		{
			auto tick = ShellTool::GetTickCount64();
			
			DWORD flags = (DWORD)(long)lp;
			DumpProcData(*xml, flags);

			tick = ShellTool::GetTickCount64() - tick;
			if (tick > 200)
			{
				LogW( GetObjectName().c_str(), "tick=%lld", tick);
			}
		}
		else
		{
			ASSERT(FALSE);
		}
		return 0;
	}
#endif
	default:
	{
		break;
	}
	}

	return 0;
}

long Handler::SetTimer(long& timerId,UINT interval)
{
	if (timerId)
	{
		KillTimer(timerId);
	}

	return timerId=mInternalData->SetTimer(interval);
}

void Handler::KillTimer(long& timerId)
{
	mInternalData->KillTimer(timerId);
}

//parent对child作弱引用
//child对parent作强引用
int Handler::AddChild(weak_ptr<Handler> child, string name)
{
	if (IsMyselfThread())
	{
		return mInternalData->AddChildHelper(child, name);
	}

	/*
	XiongWanPing(qoder) 2026.12.24
	跨线程注册改成异步投递,不再同步send:
	1)返回值在维护代码里没有任何使用点(全仓查过=、if、return三种接法都没有),同步等换不来东西;
	2)同步等要求本线程在对端回话之前继续派发消息,win32线程做不到,这正是死锁的那条边;
	3)原来的写法还把本线程栈上weak_ptr的地址投进了别人的队列。
	这里按值取shared_ptr而不是照抄weak_ptr:异步窗口里得有人保活。
	*/
	auto childShared = child.lock();
	if (!childShared)
	{
		LogW(TAG, "fail AddChild,child expired,name=%s", name.c_str());
		return -1;
	}

	auto info = make_shared<tagAddChild>();
	info->mSelfRef = info;
	info->mChild = childShared;
	info->mName = name;

	/*
	投递之前先把"绑定"(mThreadId+looper)就地做掉,否则AddChild之后紧接着对child的post/send
	会因为未绑定looper或未Create被丢掉,而维护代码里这种写法非常多。
	绑定的值和AddChildHelper里算出来的一致,做两遍是幂等的;
	写进mChildren和跑OnCreate仍按FIFO排在队列里,派发顺序不变。
	只接受全新的普通child(判据在TryPreBind里,和AddChildHelper同锁),其余原样交给注册消息。
	*/
	//looper自己的mInternalData->mLooper是空的(只有普通child会被AddChildHelper赋值),所以分两种取法
	auto parentLooper = IsLooper() ? dynamic_pointer_cast<Looper>(shared_from_this()) : mInternalData->GetLooper();
	bool preBound = childShared->mInternalData->TryPreBind(parentLooper, mThreadId);

	auto ret = postMessage(BM_ADD_CHILD, (WPARAM)info.get());
	if (ret)
	{
		info->mSelfRef = nullptr;
		if (preBound)
		{
			/* 注册没排进去,放行也不能留着,恢复成AddChild之前的未绑定状态 */
			childShared->mInternalData->UndoPreBind();
		}
	}
	return (int)ret;
}

//避免在.h文件中引用Loop接口
int Handler::PostDisposeHelper(WPARAM wp)
{
	if (IsCreated())
	{
		auto looper = mInternalData->GetLooper();//跨线程读取要拿副本(R-13)
		if (!looper)
		{
			LogW(TAG,"fail %s due to looper is null", __func__);
			return -2;
		}

		/* 把真实的入队结果透传给PostDispose,失败时调用方还能把所有权拿回去(R-10/R-40) */
		return (int)looper->postMessage(BM_POST_DISPOSE, (WPARAM)wp);
	}
	else
	{
		LogW(TAG,"fail %s", __func__);
	}

	return -1;
}

void Handler::OnDestroy()
{
	ASSERT(IsMyselfThread());
	mInternalData->mTickDestroy = ShellTool::GetTickCount64();
	mInternalData->mOnDestroyCalled = true;

	MarkDestroyed();

	/*
	XiongWanPing(qoder) 2026.12.17
	M4同类问题(实施中发现):原来这里边迭代mChildren边调用child->sendMessage(BM_DESTROY),
	而child的最后一个引用可能就是下面这个局部shared_ptr——它一析构就会走
	RemoveChildWeakRef回到本容器erase,迭代器当场失效,属于已存在的UB。
	这里只把"键"抄出来迭代,不额外持有强引用:
	实测过把shared_ptr收集到vector里(迭代完再统一释放)会改变对象的生命周期——
	child(尤其是子looper)的最后一个引用会改到parent线程的OnDestroy末尾才掉,
	于是子looper在自己的线程之外被析构,后续用例直接c0000005。
	保持"每次循环结束即释放"和原实现完全一致,只消掉迭代器失效问题。
	*/
	std::vector<long> tokens;
	for (auto& iter : mInternalData->mChildren)
	{
		tokens.push_back(iter.first);
	}

	for (auto token:tokens)
	{
		auto iter = mInternalData->mChildren.find(token);
		if (iter == mInternalData->mChildren.end())
		{
			//上面的通知过程可能已经把它摘掉(允许重入),跳过即可
			continue;
		}

		auto child = iter->second.lock();
		if (!child)
		{
			mInternalData->mChildren.erase(iter);
			continue;
		}

		if (child->IsLooper())
		{
			auto looper = dynamic_pointer_cast<Looper>(child);
			looper->PostQuitMessage();
		}
		else
		{
			child->sendMessage(BM_DESTROY);//这里不能使用postMessage,原因:不能保证在处理post message时的child有效性
		}
	}

	if (IsLooper())
	{
		//looper mSelfRef是由looper thread entry特殊处理的
		//do nothing here
	}
	else
	{
		if (mInternalData->mPassive && mInternalData->mSelfRef)
		{
			PostDispose(mInternalData->mSelfRef);
		}

		/* 原来直接解引用mLooper,handler尚未绑定looper时这里就是空指针崩溃(R-13) */
		auto looper = mInternalData->GetLooper();
		if (!looper)
		{
			LogW(TAG,"fail Destroy due to looper is null,name=%s", GetObjectName().c_str());
			return;
		}

		looper->sendMessage(BM_HANDLER_DESTROY, (WPARAM)this);

	}
}

//会在handler所属looper中调用本接口
//返回handler大致使用的字节数
ULONGLONG Handler::memoryUsed_impl()
{
	return sizeof(Handler)+sizeof(tagHandlerInternalData);
}

//返回大致使用的字节数
ULONGLONG Handler::memoryUsed()
{
	ULONGLONG bytes = 0;
	auto fn = [this,&bytes]() {
		
		bytes = memoryUsed_impl();
	};

	if (IsMyselfThread())
	{
		fn();
	}
	else
	{
		sendRunnable(fn);
	}

	return bytes;
}

//说明:
//对Handler来说,主动调用Create()没太大意义,并且很容易忘记调用它
//所以约定BM_CREATE是可选的
//考虑到一般都会调用AddChild,所以在AddChild()中会适时触发BM_CREATE
//注意有可能跨looper来调用Create或AddChild,所以BM_CREATE都采用sendMessage来触发
void Handler::Create(shared_ptr<Handler> parent)
{
	auto ret = -1;
	if (parent)
	{
		ret = parent->AddChild(shared_from_this());
	}

	/*
	XiongWanPing(qoder) 2026.12.24
	跨线程AddChild现在只是把注册投进队列(ret==0不再意味着已Create),BM_CREATE由AddChildHelper补发。
	这里再自己发一次就变成从本线程同步等应答(win32线程上正是那条死锁边),所以按mBindPending跳过。
	*/
	if (ret==0 && !mInternalData->mCreated && !mInternalData->mBindPending)
	{
		sendMessage(BM_CREATE);
	}
}

void Handler::beforeCreate()
{

}

/*
某些业务有如下需求:
基类OnCreate()需要在子类OnCreate()完成之后执行一些操作
为此引入本接口
*/
void Handler::afterCreate()
{

}

//本接口用来初始化
//所有的Handler子类，都可在OnCreate()中初始化
void Handler::OnCreate()
{
	//LogV("%s::OnCreate",GetObjectName().c_str());
	mInternalData->mOnCreateCalled = true;
}

Loop *Handler::GetCurrentLooper()
{
	return Looper::CurrentLooper();
}

//根据name来返回mChildren中匹配的子对象,不递归
shared_ptr<Handler> Handler::GetChild(const string& name, Handler *afterHandler)
{
	if (!IsCreated())
	{
		return nullptr;
	}

	ASSERT(IsMyselfThread());

	bool needAfter = (afterHandler!=nullptr);
	for (auto iter = mInternalData->mChildren.begin(); iter != mInternalData->mChildren.end(); ++iter)
	{
		auto child = iter->second.lock();
		if (!child)
		{
			continue;
		}
		
		if (needAfter && child.get() != afterHandler)
		{
			continue;
		}

		if (child->GetObjectName() == name)
		{
			return child;
		}
	}

	return nullptr;
}

//返回指定id的child,不递归
shared_ptr<Handler> Handler::GetChild(LONG_PTR id)
{
	if (!IsCreated())
	{
		return nullptr;
	}

	ASSERT(id);
	if (IsMyselfThread())
	{
		return mInternalData->GetChild_Impl(id);
	}

	tagFindObjectInfo info;
	sendMessage(BM_GET_CHILD, (WPARAM)&info, (LPARAM)id);
	return info.mHandler;
}

//规定url中多层采用/分隔
shared_ptr<Handler> Handler::FindObject(const string& url)
{
	if (!IsCreated())
	{
		return nullptr;
	}

	if (IsMyselfThread())
	{
		return mInternalData->FindObject_Impl(url);
	}

	tagFindObjectInfo info;
	sendMessage(BM_FIND_OBJECT, (WPARAM)&info,(LPARAM)&url);
	return info.mHandler;
}

string Handler::GetUrl()const
{
	if (!IsCreated())
	{
		return "";
	}

	string url= GetObjectName();
	auto parent = mInternalData->mParent;
	while (parent)
	{
		url = parent->GetObjectName() + "/" + url;
		if (parent->IsLooper())
		{
			break;
		}

		parent = parent->mInternalData->mParent;
	}

	return url;
}

void Handler::Destroy()
{
	if (!IsCreated())
	{
		int x = 0;
		return;
	}

	if (mInternalData->mDestroy)
	{
		int x = 0;
	}
	else
	{
		mInternalData->mDestroy = true;

		/*
		XiongWanPing(qoder) 2026.12.26
		win32线程(MFC UI线程TLS挂的是借自池的栈looper)做同步send正是looperimpl.cpp:963断言禁止的场景:
		调用方只干等不派活,目标looper若卡在驱动上就是关窗卡死/关闭时连环assert的根源.
		改法:postRunnable把"自我sendMessage(BM_DESTROY)"投递回自己的looper(postRunnable内部持shared_from_this,
		handler不会早析构,晚到执行安全);任务真正跑在自有looper线程上,那里同步send合法,
		且OnDestroy里子handler必须同步级联销毁的语义(handler.cpp:651注释)完全不变.
		事件等待有界2秒:超时说明目标looper当时派不了活,BM_DESTROY仍在队列里,恢复后会自动补跑,
		调用方不再无限期挂住.真looper线程调用走原同步路径,行为与旧版一致.
		*/
		if (LooperImpl::IsStackLooperCaller())
		{
			auto self = shared_from_this();
			//XiongWanPing(qoder) 2026.12.27 改用框架Bear::Core::Event:原CreateEvent系win32原生调用,
			//hi3516/t21交叉编译无这些符号;Event语义等价(手动复位+有界Wait)
			auto ev = make_shared<Event>(true, false);
			postRunnable([self, ev]()
			{
				self->sendMessage(BM_DESTROY);
				ev->Set();
			});
			if (!ev->Wait(2000))
			{
				LogW(TAG, "Destroy bounded wait timeout,name=%s", GetObjectName().c_str());
			}
			return;
		}

		sendMessage(BM_DESTROY);
	}
}

//原生looper中调用时,可成功取消用postRunnable和postDelayedRunnable投递并且还没执行的Runnable
//跨looper调用时，无法取消postRunnable投递的Runnable,可以取消用postDelayedRunnable投递并且还没执行的Runnable
//更高效的办法是在Runnable子类中用bool mCancel变量标记，在Run()中检查mCancel为true时直接返回，也能达到取消的效果
void Handler::cancelRunnable(shared_ptr<Runnable> obj)
{
	if (!IsCreated() || !obj)
	{
		return;
	}

	tagCancelRunnable info;
	info.mHandler = shared_from_this();
	info.mRunnable = obj;
	sendMessage(BM_CANCEL_RUNNABLE, (WPARAM)&info);
}

LRESULT Handler::postRunnable(shared_ptr<Runnable> obj)
{
	if (!IsMessageChannelReady() || !obj)
	{
		LogW(TAG,"fail %s,IsCreated()=%d",__func__, IsCreated());
		return -1;
	}

	//发现直接投递的Runnable没法用cancelRunnable来取消
	//为了支持cancel,改用postDelayedRunnable延时来做

	auto info = make_shared<tagDelayedRunnable>();
	info->mHandler = shared_from_this();
	info->mRunnable = obj;
	info->mSelfRef = info;
	auto ret=postMessage(BM_POST_RUNNABLE, (WPARAM)info.get());
	if (ret)
	{
		info->mSelfRef = nullptr;
	}
	return ret;
}

//obj如果没有外部引用,在Runnable执行后或者RemoveAllTimer时会被销毁
LRESULT Handler::postDelayedRunnable(shared_ptr<Runnable> obj, UINT ms)
{
	if (!IsMessageChannelReady() || !obj)
	{
		LogW(TAG,"%s fail",__func__);
		ASSERT(FALSE);
		return -1;
	}

	auto info = make_shared<tagDelayedRunnable>();
	info->mSelfRef = info;
	info->mHandler = shared_from_this();
	info->mRunnable = obj;
	info->mDelayedMS = ms;

	auto ret=postMessage(BM_POST_RUNNABLE,(WPARAM)info.get());
	if (ret)
	{
		info->mSelfRef = nullptr;

		LogW(TAG,"%s fail", __func__);
		ASSERT(FALSE);
	}

	return ret;
}

bool Handler::IsCreated()const
{
	return mInternalData->mCreated;
}

/*
XiongWanPing(qoder) 2026.12.24
消息通道可否投递:已Create,或者跨线程AddChild已受理(绑定在本线程做完,mBindPending为true)。
后者这段窗口里OnCreate还没跑,但BM_CREATE已经排在同一条队列的前面,
现在投进去的消息一定在它之后派发,所以放开是安全的。
Create()本身、Destroy、GetChild/FindObject这类"要求对象已经活着"的接口不看本标志,仍然用IsCreated()。
*/
bool Handler::IsMessageChannelReady()const
{
	return mInternalData->mCreated || mInternalData->mBindPending;
}

bool Handler::IsDestroyed()const
{
	return mInternalData->mDestroy;
}

bool Handler::MaybeLongBlock()const
{
	return mInternalData->mMaybeLongBlock;
}

shared_ptr<Handler> Handler::GetParent()const 
{
	return mInternalData->mParent;
}

LONG_PTR Handler::GetId()const
{
	return mInternalData->mId;
}

void Handler::SetId(LONG_PTR id)
{
	mInternalData->mId = id;
}

bool Handler::IsLooper()const
{
	return mInternalData->mIsLooper;
}

LPVOID Handler::GetLooperHandle()
{
	auto looper = mInternalData->GetLooper();//跨线程读取要拿副本(R-13)
	if (IsCreated() && looper)
	{
		return looper->GetLooperHandle();
	}

	return nullptr;
}

void Handler::MarkDestroyed()
{
	mInternalData->mDestroy = true;
}

//M1:mChildren的键,构造时取号,进程内单调递增且永不复用
long Handler::GetRegistryToken()const
{
	return mInternalData->mRegistryToken;
}

void Handler::GetChildren(std::unordered_map<long*, weak_ptr<Handler>>& items)
{
	/*
	M1:内部键已换成token,这里按调用方原有的签名重建地址键。
	已失效的weak_ptr不再输出(调用方拿到也只能lock失败,且现网调用点只读value,
	例证 projects/libmaster/src/websocket/iotwsmanager.cpp:17-42)。
	*/
	items.clear();
	for (auto& iter : mInternalData->mChildren)
	{
		auto child = iter.second.lock();
		if (child)
		{
			items[(long*)child.get()] = iter.second;
		}
	}
}

UINT Handler::BindMessage_(PFN_OnMessage entry)
{
	auto msg = AllocMessageId();
	BindMessageEx_(msg, entry);
	return msg;
}

int Handler::BindMessageEx_(UINT msg, PFN_OnMessage entry)
{
	if (msg < BM_NULL)
	{
		mInternalData->mMessageEntries[msg] = entry;
		return 0;
	}

	return -1;
};

//返回BM_NULL表示失败
UINT Handler::AllocMessageId()
{
	if (mInternalData->mNextAllocMessageId < BM_NULL)
	{
		return mInternalData->mNextAllocMessageId++;
	}

	return BM_NULL;
}

void Handler::HandleMessage(shared_ptr<Message> obj)
{
	UNUSED(obj);
}

string Handler::GetObjectName()const
{
	return mInternalData->GetName();
}

void Handler::SetObjectName(const string& name)
{
	mInternalData->SetName(name);
}

void Handler::OnPrepareDestructor()
{
	ASSERT(IsMyselfThread());

	mInternalData->OnPrepareDestructor();
}

#ifdef _DEBUG

void HandlerDebug::DumpAll()
{
	tagHandlerInternalData::DumpAll();
}
#endif

#ifdef _CONFIG_HANDLER_PROC
using namespace FileSystem;

int Handler::OnProcDataGetter(const string& name, string& desc)
{
	LogW(TAG,"请在子类实现 %s.%s%s", GetObjectName().c_str(), name.c_str(), desc.c_str());
	ASSERT(FALSE);
	return -1;
}

//test
//int mAge = 4;
//string mName;
int Handler::OnProcDataSetter(string name, int value)
{
	UNUSED(name);
	UNUSED(value);

	return eSetterResult_InvalidName;
}

int Handler::OnProcDataSetter(string, bool)
{
	ASSERT(FALSE);
	return eSetterResult_InvalidName;
}

int Handler::OnProcDataSetter(string, BYTE)
{
	ASSERT(FALSE);
	return eSetterResult_InvalidName;
}

int Handler::OnProcDataSetter(string name, DWORD value)
{
	LogW(TAG,"name=%s,value=%d", name.c_str(), value);
	ASSERT(FALSE);
	return eSetterResult_InvalidName;
}

int Handler::OnProcDataSetter(string, WORD)
{
	ASSERT(FALSE);
	return eSetterResult_InvalidName;
}

int Handler::OnProcDataSetter(string, double)
{
	ASSERT(FALSE);
	return eSetterResult_InvalidName;
}

int Handler::OnProcDataSetter(string, LONGLONG)
{
	ASSERT(FALSE);
	return eSetterResult_InvalidName;
}

int Handler::OnProcDataSetter(string, ULONGLONG)
{
	ASSERT(FALSE);
	return eSetterResult_InvalidName;
}

int Handler::OnProcDataSetter(string, string)
{
	ASSERT(FALSE);
	return eSetterResult_InvalidName;
}

int Handler::totalCount()
{
	auto v = 0;
#ifdef _CONFIG_MONITOR_HANDLER
	v = tagHandlerInternalData::GetHandlerCount();
#endif
	return v;
}

int Handler::fetchHandlerInfo(JsonObject& json)
{
	int ret = -1;
#ifdef _CONFIG_MONITOR_HANDLER
	ret = tagHandlerInternalData::fetchHandlerInfo(json);
#endif
	return ret;
}

void Handler::DumpProcData(string& xmlAck, DWORD flags)
{
	bool debug = false;
	if (!IsMyselfThread())
	{
		if (debug)
		{
			LogV(TAG,"%s skip %s due to NOT local looper", GetObjectName().c_str(), __func__);
		}

		return;
	}

	string xml;

	string name = GetObjectName();
	if (name.empty())
	{
		name = "_";
	}
	char ch = name[0];
	if (isdigit(ch))
	{
		name = "_" + name;//xml字段名字不能以数字开头
	}

	xml += StringTool::Format("<%s>", name.c_str());
	bool hasData = false;
	{
		if (debug)
		{
			if (mProcNode)
			{
				LogV(TAG,"mProcNode is exists");
			}
			else
			{
				LogV(TAG,"mProcNode is null");
			}
		}

		if (mProcNode)
		{
			mProcNode->DumpData(xml);
			hasData = true;
		}

		{
			string xmlChild;
			/*
			XiongWanPing(qoder) 2026.12.17
			M4同类问题:这里是"边迭代容器边sendMessage",等待应答期间会重入派发,
			其它handler的清理流程可能在本容器里erase,迭代器当场失效。
			所以只把"键"抄出来迭代;不要改成收集shared_ptr副本,那会把child的
			最后一个引用压到本函数末尾才释放,子looper会在非自己的线程上析构。
			*/
			std::vector<long> tokens;
			auto& mapChild = mInternalData->mChildren;
			for (auto& iter : mapChild)
			{
				tokens.push_back(iter.first);
			}

			for (auto token:tokens)
			{
				auto iter = mapChild.find(token);
				if (iter == mapChild.end())
				{
					continue;
				}

				auto item = iter->second.lock();
				if (item && !item->MaybeLongBlock())
				{
					//LogV(TAG,"item=[%s]", item->GetObjectName().c_str());
					item->sendMessage(BM_DUMP_PROC_DATA, (WPARAM)&xmlChild, (LPARAM)(LONGLONG)flags);//item有可能位于其他线程
				}
			}

			if (xmlChild.empty())
			{
				if (debug)
				{
					LogV(TAG,"xmlChild is empty");
				}
			}
			else
			{
				if (debug)
				{
					LogV(TAG,"xmlChild=%s", xmlChild.c_str());
				}
				xml += StringTool::Format("<%s>%s</%s>", CHILD_NODE_NAME, xmlChild.c_str(), CHILD_NODE_NAME);

				hasData = true;
			}
		}
	}

	if (hasData || (flags & 1))
	{
		xml += StringTool::Format("</%s>", name.c_str());
		xmlAck += xml;
	}
}

#endif

}
}

