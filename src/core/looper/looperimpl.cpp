#include "stdafx.h"
#include "looper/looperimpl.h"
#include "timermanager.h"
#include "timerextrainfo.h"
#include "looper.h"
#include "base/stringtool.h"
#include "base/object.h"
#include "message.inl"
#include "handlerinternaldata.h"
#include "looperinternaldata.h"
#include "profiler.h"

#ifdef _MSC_VER_DEBUG
#define new DEBUG_NEW
#endif

using namespace std;

namespace Bear {
namespace Core
{
#define TAG "LooperImpl"
#ifdef _MSC_VER
static __declspec(thread) LooperImpl *gBaseLooper = NULL;
#else
#define CloseHandle close
static __thread LooperImpl *gBaseLooper = NULL;
#endif

struct tagCreateExitEventInfo
{
	shared_ptr<Event> mEvent;
};

LooperImpl *LooperImpl::CurrentLooper()
{
	if (!gBaseLooper)
	{
		//LogV(TAG,"gBaseLooper is null");
	}

	return gBaseLooper;
}

bool LooperImpl::IsStackLooperCaller()
{
	/*
	XiongWanPing(qoder) 2026.12.26
	与looperimpl.cpp同步send断言同源:TLS无looper(纯win32线程)或挂栈looper(MFC UI线程借自池)都算win32侧调用,
	这类线程干等不派活,不能对它做无界同步send.
	*/
	auto cur = CurrentLooper();
	return (!cur) || cur->mLooperInternalData->mIsStackLooper;
}

bool LooperImpl::IsQuiting()const
{
	return mLooperInternalData->mBMQuit;
}

bool LooperImpl::IsRunning()const
{
	return mLooperInternalData->mLooperRunning;
}

/*
XiongWanPing(qoder) 2026.12.17
sendMessage同步等待应答的超时上限,单位ms,0表示无限等待(保持改动前的行为可回退)。
默认取0而不是某个有限值:框架内部多处sendMessage传的是发送方栈上的地址或this,
超时放弃等待会让对端读到已析构的对象,风险大于收益;
死等的可观测性由"慢应答告警"(mSendAckSlowCount)提供,确认过调用点确实不携带
发送方拥有的指针之后,再针对具体场景SetSendAckTimeoutMs。
*/
static UINT gSendAckTimeoutMs = 0;

/*
全局累计的sendMessage等待应答超时次数:超时可能发生在用完即回收的stack looper上,
per-looper计数会随之消失,所以再留一份全局的(做成文件级static,避免CORE_EXPORT导出静态数据成员)。
*/
static std::atomic<ULONGLONG> gSendAckTimeoutCountTotal{ 0 };

/* 等待应答超过2秒的次数,同样保留一份全局计数,含义见sendMessageHelper里的慢应答告警 */
static std::atomic<ULONGLONG> gSendAckSlowCountTotal{ 0 };

ULONGLONG LooperImpl::GetGlobalSendAckTimeoutCount()
{
	return gSendAckTimeoutCountTotal.load();
}

ULONGLONG LooperImpl::GetGlobalSendAckSlowCount()
{
	return gSendAckSlowCountTotal.load();
}

void LooperImpl::SetSendAckTimeoutMs(UINT ms)
{
	gSendAckTimeoutMs = ms;
}

UINT LooperImpl::GetSendAckTimeoutMs()
{
	return gSendAckTimeoutMs;
}

ULONGLONG LooperImpl::GetSendAckTimeoutCount()const
{
	return mLooperInternalData->mSendAckTimeoutCount;
}

ULONGLONG LooperImpl::GetSendAckSlowCount()const
{
	return mLooperInternalData->mSendAckSlowCount;
}

ULONGLONG LooperImpl::GetDropPostCount()const
{
	return mLooperInternalData->mDropPostCount;
}

ULONGLONG LooperImpl::GetDropSendCount()const
{
	return mLooperInternalData->mDropSendCount;
}

ULONGLONG LooperImpl::GetCrossThreadTimerRejectCount()const
{
	return mLooperInternalData->mCrossThreadTimerRejectCount;
}

ULONGLONG LooperImpl::GetCrossThreadCancelRejectCount()const
{
	return mLooperInternalData->mCrossThreadCancelRejectCount;
}

/*
丢弃消息/拒绝跨线程调用的日志限频:同一looper首次立即打印,之后每5秒最多一条。
looper停止后app可能持续post,不限频会把日志刷爆(R-33)。
计数不受限频影响,始终累加。
*/
static bool shouldLogChannelDiag(tagLooperInternalData *data)
{
	auto tick = ShellTool::GetTickCount64();
	if (tick - data->mTickDropLog < 5000)
	{
		return false;
	}

	data->mTickDropLog = tick;
	return true;
}

void LooperImpl::SetCurrentLooper(LooperImpl *looper)
{
	if (looper)
	{
		ASSERT(!gBaseLooper);
	}

	gBaseLooper = looper;
}

/*
XiongWanPing(qoder) 2026.12.17
Object()在"当前线程没有可用looper"时的限频诊断:计数始终累加,日志每5秒最多一条。
*/
static std::atomic<ULONGLONG> gObjectNoLooperCount{ 0 };
static std::atomic<ULONGLONG> gObjectNoLooperTick{ 0 };

shared_ptr<Handler> LooperImpl::Object(const string& url)
{
	auto looper = LooperImpl::CurrentLooper();
	if (looper && !looper->mLooperInternalData->mIsStackLooper)
	{
		return looper->FindObject(url);
	}

	/*
	原来这里静默返回nullptr(ASSERT被注释掉),app侧只表现为"_Object拿不到对象"而查不出原因。
	两种拿不到查询根的情况现在都会留下痕迹:
	1)当前线程根本不是looper线程(TLS为空)——MFC的UI线程就是这种;
	2)当前线程正卡在sendMessage等待里,此时TLS上是池借出的stack looper,
	  它没有消息泵、对象树恒为空,拿它当根去查一定查不到。
	正确做法是让发起查询的线程本身成为一个Looper,或者用
	Looper::GetMainLooper()->FindObject(url)这类明确指向某个looper的写法。
	*/
	auto total = ++gObjectNoLooperCount;
	auto tick = ShellTool::GetTickCount64();
	auto last = gObjectNoLooperTick.load();
	if (total == 1 || tick - last >= 5000)
	{
		gObjectNoLooperTick = tick;
		LogE(TAG, "Object(%s) fail:current thread has no usable looper(stackLooper=%d,total=%llu);lookup must run on a looper thread",
			url.c_str(), looper ? 1 : 0, total);
	}

	return nullptr;
}

LooperImpl::LooperImpl()
{
	mLooperInternalData = make_shared<tagLooperInternalData>(this);

#ifdef _DEBUG
	LogV(TAG,"%s(%s),this=%p", __func__,mThreadName.c_str(),this);
#endif
	mInternalData->mIsLooper = true;
	mThreadId = 0;
	mLooperHandle = INVALID_HANDLE_VALUE;

	mInternalData->SetActiveObject();
	mLooperTick = ShellTool::GetTickCount64();
}

LooperImpl::~LooperImpl()
{
	//在非looper线程中发消息给looper时会创建临时looper
	//如果需要频繁的从非looper线程中发looper消息,可调用Looper::BindTLSLooper()来绑定
	//LogV(TAG,"%s,name=%s", __func__, mThreadName.c_str());//这里打印消息，可避免无意中创建太多临时looper,影响性能.
	LONGLONG tick = 0;
	if (mLooperInternalData->mTickStartQuit)
	{
		tick=ShellTool::GetTickCount64() - mLooperInternalData->mTickStartQuit;
	}

	LogV(TAG,"%s(%s),this=%p,quit tick=%lld", __func__, mThreadName.c_str(), this,tick);

	ASSERT(!mLooperInternalData->mLooperRunning);
	ASSERT(mLooperInternalData->mExitEvents.size() == 0);

	if (mLooperHandle != (HANDLE)INVALID_HANDLE_VALUE)
	{
		CloseHandle(mLooperHandle);
		mLooperHandle = (HANDLE)INVALID_HANDLE_VALUE;
	}

	auto& msgList = mLooperInternalData->mMessageList;
	bool messageEmpty = msgList.empty();

	if (!messageEmpty)
	{
		bool fatalError = true;
		auto nc = msgList.size();
		tagLoopMessageInternal msg;
		if (nc == 1)
		{
			msg = msgList.front();
			if (msg.mMsg == BM_NULL)
			{
				fatalError = false;
			}
		}

		if (fatalError)
		{
			LogW(TAG,"fatal error,message pending in queue,please check app logic,nc=%d", nc);
			if (!mLooperInternalData->mAttachThread)
			{
				ASSERT(FALSE);
			}
		}
	}

	//ASSERT(messageEmpty);

#if defined _CONFIG_PROFILER
	if (mProfiler)
	{
		delete mProfiler;
		mProfiler = nullptr;
	}
#endif

}

LRESULT LooperImpl::OnMessage(UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg)
	{
	case BM_HANDLER_DESTROY:
	{
		auto handler = (Handler*)wp;
		auto obj = handler->shared_from_this();
		mLooperInternalData->mDestroyedHandlers[handler] = obj;

		if (!mLooperInternalData->mTimerGC)
		{
			SetTimer(mLooperInternalData->mTimerGC,1);
		}

		auto count = mLooperInternalData->mDestroyedHandlers.size();
		if (count > 100)
		{
			LogV(TAG,"this=%p,thread=%s,gc size=%d", this, mThreadName.c_str(), count);
		}

		return 0;
	}
	case BM_POST_DISPOSE:
	{
		auto info = (Core::tagAutoObject*)wp;
		info->clear();
		mLooperInternalData->gc();
		return 0;
	}

	case BM_QUIT:
	{
		if (!mLooperInternalData->mBMQuit)
		{
			mLooperInternalData->mExitCode = (long)wp;
			mLooperInternalData->mTickStartQuit = ShellTool::GetTickCount64();
			postMessage(BM_DESTROY);
			OnBMQuit();
		}
		break;
	}
	case BM_CREATE_EXIT_EVENT:
	{
		tagCreateExitEventInfo *info = (tagCreateExitEventInfo *)wp;
		info->mEvent = CreateExitEvent_Impl();
		return 0;
	}

#if defined _CONFIG_PROFILER
	case BM_PROFILER_START:
	{
		if (mEnableProfiler && mProfiler)
		{
			return 0;
		}
		
		if (!mProfiler)
		{
			mProfiler = new tagProfiler;
		}

		mProfiler->clear();
		mProfiler->startTick = ShellTool::GetTickCount64();
		mEnableProfiler = true;

		return 0;
	}
	case BM_PROFILER_STOP:
	{
		if (mEnableProfiler && mProfiler)
		{
			mProfiler->stopTick = ShellTool::GetTickCount64();
		}
		
		mEnableProfiler = false;

		//不要删除mProfiler

		return 0;
	}
#endif

	}

	return __super::OnMessage(msg, wp, lp);
}

void LooperImpl::OnTimer(long id)
{
	if (id == mLooperInternalData->mTimerGC)
	{
		mLooperInternalData->gc();
		auto n = mLooperInternalData->mSeqGC;
		if (n > 0)
		{
			auto interval = (n + 1) * n / 2;
			auto ms = MIN(1000, interval);
			SetTimer(mLooperInternalData->mTimerGC, ms);
		}
		return;
	}

	__super::OnTimer(id);
}

void LooperImpl::OnBMQuit()
{
	ASSERT(!mLooperInternalData->mBMQuit);
	mLooperInternalData->mBMQuit = true;
	//LogV(TAG,"%s,mBMQuit=%d",mThreadName.c_str(),mBMQuit);

	ASSERT(mLooperInternalData->mTimerCheckQuitLooper == 0);
	if(mLooperInternalData->mTimerCheckQuitLooper == 0)
	{
		/*
		注意:如果CanQuitLooperNow()返回false时,并且后续动作不能主动触发looper,
		则需要主动定时触发CanQuitLooperNow()，否则looper有可能死等待
		*/
		mLooperInternalData->mTimerCheckQuitLooper = SetTimerEx(10);//定时检查CanQuitLooperNow()
	}
}

//looper析构函数执行比较慢时,app退出和looper析构可能竞争,即使采用shared_ptr也不能解决
//所以通过事件来解决，在app退出之前等待事件触发
int LooperImpl::SetExitEvent(shared_ptr<Event> exitEvent)
{
	if (IsRunning())
	{
		ASSERT(FALSE);
		return -1;
	}

	mLooperInternalData->mExitEvent = exitEvent;
	return 0;
}

void LooperImpl::Create(shared_ptr<Handler> parent)
{
	auto ret=Start();
	if (ret == 0)
	{
		if (parent)
		{
			parent->AddChild(shared_from_this());
		}
	}
}

void LooperImpl::Destroy()
{
	PostQuitMessage(0);
}

int LooperImpl::PostQuitMessage(long exitCode)
{
	if (!IsRunning())
	{
		return 0;
	}

	postMessage(BM_QUIT, (WPARAM)exitCode);
	return 0;
}

void LooperImpl::KillTimer(long& timerId)
{
	KillTimer(this, timerId);
}

long LooperImpl::SetTimer(long& timerId, UINT interval)
{
	if (timerId)
	{
		KillTimer(timerId);
	}

	return timerId = SetTimer(this,interval);
}

long LooperImpl::SetTimerEx(UINT interval, shared_ptr<tagTimerExtraInfo> info)
{
	return SetTimerEx(this, interval, info);
}

void LooperImpl::OnDestroy()
{
	__super::OnDestroy();
	//LogV(TAG,"%s(%s)", __func__, mThreadName.c_str());
}

int LooperImpl::Wakeup()
{
	postMessage(BM_NULL);
	return 0;
}

long LooperImpl::SetTimer(Handler *handler, UINT interval)
{
	return SetTimerEx(handler, interval);
}

void LooperImpl::KillTimer(Handler *handler, long& timerId)
{
	if (!handler)
	{
		ASSERT(FALSE);
		return ;
	}

	if (!IsCurrentThread())
	{
		/*
		XiongWanPing(qoder) 2026.12.17
		Release下ASSERT被编译掉,跨线程KillTimer原来是彻底静默(R-19):
		上层以为定时器已停,实际还在回调。这里维持拒绝的行为不变,但一定要留下痕迹。
		*/
		++mLooperInternalData->mCrossThreadTimerRejectCount;
		if (shouldLogChannelDiag(mLooperInternalData.get()))
		{
			LogE(TAG,"cross-thread KillTimer rejected,handler=%p,call it in the handler's looper thread,rejectTotal=" FMT_LONGLONG,
				(void*)handler, (ULONGLONG)mLooperInternalData->mCrossThreadTimerRejectCount);
		}

		ASSERT(FALSE);
		return ;
	}

	auto timerMan = LooperImpl::GetTimerManager();
	timerMan->KillTimer(handler, timerId);
}

long LooperImpl::SetTimerEx(Handler *handler, UINT interval, shared_ptr<tagTimerExtraInfo> info)
{
	if (!handler)
	{
		ASSERT(FALSE);
		return 0;
	}

	if (!IsCurrentThread())
	{
		/* 同KillTimer:Release下不能静默拒绝跨线程SetTimer,返回0且计数(R-19) */
		++mLooperInternalData->mCrossThreadTimerRejectCount;
		if (shouldLogChannelDiag(mLooperInternalData.get()))
		{
			LogE(TAG,"cross-thread SetTimer rejected,handler=%p,interval=%u,rejectTotal=" FMT_LONGLONG,
				(void*)handler, interval, (ULONGLONG)mLooperInternalData->mCrossThreadTimerRejectCount);
		}

		ASSERT(FALSE);
		return 0;
	}

	if (!handler->IsCreated())
	{
		LogW(TAG,"fail set timer,handler is NOT created");
		return 0;
	}

	if (!IsLooper())
	{
		if (handler->IsDestroyed())
		{
			if (mLooperInternalData->mDestroyedHandlers.find(handler) == mLooperInternalData->mDestroyedHandlers.end())
			{
				LogW(TAG,"fail set timer,handler is destroyed");
				return 0;
			}
		}
	}

	auto timerMan = GetTimerManager();
	auto timerId = handler->mInternalData->NextTimerId();
	timerMan->SetTimer(handler, timerId, interval, info);
	postMessage(BM_NULL); /* 投递消息保证重新计算等待时间 */
	return timerId;
}

long LooperImpl::SetTimer(shared_ptr<Handler>handler, UINT interval)
{
	return SetTimerEx(handler, interval);
}

void LooperImpl::KillTimer(shared_ptr<Handler>handler, long& timerId)
{
	if (!handler)
	{
		return ;
	}

	KillTimer(handler.get(), timerId);
}

long LooperImpl::SetTimerEx(shared_ptr<Handler>handler, UINT interval, shared_ptr<tagTimerExtraInfo> info)
{
	if (!handler)
	{
		ASSERT(FALSE);
		return 0;
	}

	return SetTimerEx(handler.get(), interval, info);
}

void LooperImpl::SingleStep()
{
#if defined _CONFIG_PROFILER
	if (mEnableProfiler)
	{
		mProfiler->totalSteps++;
	}
#endif

	tagLoopMessageInternal msg;
	int ret = getMessage(msg);
	if (ret == 0)
	{

#if defined _CONFIG_PROFILER
		if (mEnableProfiler)
		{
			mProfiler->msgCount++;
			
		}
#endif

#ifdef _CONFIG_DEBUG_LOOPER
		auto tick = ShellTool::GetTickCount64();
		string name;
		UINT msgId = 0;
		const bool isMainLooper = Looper::IsMainLooper(this);
		if (isMainLooper)
		{
			if (msg.mHandler)
			{
				name = msg.mHandler->GetName();
				msgId = msg.mMsg;
			}
		}
#endif

		/*
		注意:这里不能用ret=dispatchMessage(msg)
		message处理结果已经通过其他方式返回给message发送方 
		*/

		dispatchMessage(msg);

#ifdef _CONFIG_DEBUG_LOOPER
#error _CONFIG_DEBUG_LOOPER
		if (isMainLooper)
		{
			tick = ShellTool::GetTickCount64() - tick;
			if (tick > 200)
			{
				LogV(TAG,"main looper too slow? %s.msg=%d,tick=" FMT_LONGLONG, name.c_str(), msgId, tick);
			}
		}
#endif
	}
}

LRESULT LooperImpl::dispatchMessage(tagLoopMessageInternal& msg)
{
	LRESULT ret = -1;
	if (msg.mHandler)
	{
		ret = msg.mHandler->OnMessage(msg.mMsg, msg.mWP, msg.mLP);
	}
	else
	{
		ret = OnThreadMessage(msg);
	}

	/*
	XiongWanPing(qoder) 2026.12.17
	原来 mDone/mAck/mSendLooper 是发送方栈上的三个裸指针,存在三个问题:
	1)发送方一旦超时放弃等待,栈对象随即析构,这里继续写就是野指针;
	  现在ack是发送方与队列共享的tagSendAck,发送方放弃后仍由本消息持有,写入安全。
	2)发送方可能是sendMessage时临时构造的stack looper,用完即归还给池,裸指针会在其失效后被复用,
	  改成weak_ptr,已失效就不唤醒。
	3)顺序仍然是 先写mAck → 发布mDone → 最后Wakeup(与改动前一致):
	  Wakeup不能提到发布mDone之前,否则发送方被唤醒后读到的mDone还是false,只能重新睡下去,
	  而对端不会再发第二次唤醒,它就要一直睡到超时才返回,表现为界面间隔性卡住数秒。
	  串口等阻塞api会让应答正好落在发送方睡眠期间,踩中概率极高。
	  发送方读到mDone=true时必然能读到mAck,由atomic的release/acquire保证,无需把Wakeup提前。
	*/
	auto ack = msg.mAckObj;
	if (ack)
	{
		ack->mAck = ret;

		/* 先发布应答 */
		ack->mDone.store(true);

		/* 再唤醒发送方,让它立刻从SingleStep里取出应答返回 */
		if (msg.mWaitAck)
		{
			auto sender = ack->mSendLooper.lock();
			if (sender && sender.get() != this)
			{
				sender->Wakeup();
			}
		}
	}

	return ret;
}

LRESULT LooperImpl::OnThreadMessage(tagLoopMessageInternal& msg)
{
	ASSERT(!msg.mHandler);

	return OnMessage(msg.mMsg, msg.mWP, msg.mLP);
}

int LooperImpl::Run()
{
	while (1)
	{
		SingleStep();

		if (mLooperInternalData->mBMQuit && CanQuitLooperNow())
		{
			AutoLock lock(&mLooperInternalData->mMessageLock);
			if (mLooperInternalData->mMessageList.size() == 0)
			{
				mLooperInternalData->mLooperRunning = false;
				break;
			}
		}
	}

	return 0;
}

int LooperImpl::Start()
{
	bool newThread = true;
	return StartHelper(newThread);
}

int LooperImpl::StartRun()
{
	if (CurrentLooper())
	{
		LogW(TAG,"");
		ASSERT(FALSE);
		return -1;
	}

	bool newThread = false;
	StartHelper(newThread);
	return GetQuitCode();
}

LRESULT LooperImpl::postMessage(UINT msg, WPARAM wp, LPARAM lp)
{
	return postMessage(shared_from_this(), msg, wp, lp);
}

LRESULT LooperImpl::sendMessage(UINT msg, WPARAM wp, LPARAM lp)
{
	auto ret = sendMessage(shared_from_this(), msg, wp, lp);
	return ret;
}

long LooperImpl::_WorkThread()
{
	if (!mThreadName.empty())
	{
		ShellTool::SetThreadName(mThreadName.c_str());
	}

	mThreadId = ShellTool::GetCurrentThreadId();
	//LogV(TAG,"%s::%s,mThreadId=%d", mThreadName.c_str(), __func__, mThreadId);

	/*
	说明:在创建thread之前就要置mCreated = true;
	如果到这里才置true,由于线程调度影响，可能导致looper->Start()之后mCreate短暂为false而导致竞争关系
	影响是send/post会失败!
	*/

	OnCreate();

	Run();

	auto ret = mLooperInternalData->mExitCode;
	ASSERT(!mLooperInternalData->mLooperRunning);

	ASSERT(mInternalData->mSelfRef);
	mInternalData->mSelfRef = nullptr;//这里会自动调用delete this

	ShellTool::SetThreadName("UserWorkItem");

	return ret;
}

LPVOID LooperImpl::_WorkThreadCB(LPVOID p)
{
	LooperImpl *pThis = (LooperImpl*)p;
	gBaseLooper = pThis;

#ifdef _DEBUG
	//string name = pThis->GetObjectName();
#endif

	auto exitEvent = pThis->mLooperInternalData->mExitEvent;
	auto ret = pThis->_WorkThread();
	if (exitEvent)
	{
#ifdef _DEBUG

		//LogV(TAG,"SetEvent(%s)", name.c_str());
		//ShellTool::Sleep(3000);
#endif
		exitEvent->Set();//上层可等待此事件，确认looper完全退出
	}

	LPVOID res = (LPVOID)(LONGLONG)ret;
	return res;
}

LRESULT LooperImpl::postMessage(shared_ptr<Handler>handler, UINT msg, WPARAM wp, LPARAM lp)
{
	/*
	XiongWanPing(qoder) 2026.12.17
	返回值约定: 0=消息已入队, 非0=消息没有入队(-1 looper已停止, -2 looper从未启动)。
	原来两种丢弃都返回0,而调用方(handler.cpp的PostDispose等)是按"0表示已入队,我可以放手"来写的,
	于是消息没了、自己持有的引用也放了,变成静默丢失(R-10)。
	*/
	if (!mLooperInternalData->mLooperRunning && !mLooperInternalData->mAttachThread)
	{
		++mLooperInternalData->mDropPostCount;
		if(handler && shouldLogChannelDiag(mLooperInternalData.get()))
		{
			LogW(TAG,"skip postMessage(handler=%s,msg=%d),looper not running,dropTotal=" FMT_LONGLONG,
				handler->GetObjectName().c_str(),msg,(ULONGLONG)mLooperInternalData->mDropPostCount);
		}

		//ASSERT(FALSE);
		return -2;
	}

	tagLoopMessageInternal loopMsg;
	loopMsg.mHandler = handler;
	loopMsg.mMsg = msg;
	loopMsg.mWP = wp;
	loopMsg.mLP = lp;

	{
		if (mLooperInternalData->mAttachThread)
		{
			/* stack looper没有消息循环,所以只触发，不加空消息 */
			if (msg == BM_NULL)
			{
				
			}
			else
			{
				ASSERT(FALSE);
			}
		}
		else
		{
			AutoLock lock(&mLooperInternalData->mMessageLock);
			if (!mLooperInternalData->mLooperRunning)
			{
				/* 与mLooperRunning的写方(本looper线程)在同一把锁之外,这里在锁内再确认一次 */
				++mLooperInternalData->mDropPostCount;
				return -1;
			}
			mLooperInternalData->mMessageList.push_back(loopMsg);
		}

		if (!PostQueuedCompletionStatus(mLooperHandle))
		{
			/*
			消息已入队,唤醒失败不会丢消息(下一次定时器或IO会把它取走),
			但会造成延迟,所以只告警不改变返回值。
			*/
			if (shouldLogChannelDiag(mLooperInternalData.get()))
			{
				LogW(TAG,"fail to wakeup looper,msg=%d", msg);
			}
		}
	}

	return 0;
}


LRESULT LooperImpl::sendMessage(shared_ptr<Handler> handler, UINT msg, WPARAM wp, LPARAM lp)
{
	if (!mLooperInternalData->mLooperRunning)
	{
		/*
		XiongWanPing(qoder) 2026.12.17
		这里维持返回0:sendMessage的返回值在很多app里被当作指针或业务结果,
		改成非0的风险大于收益,所以只加计数+限频日志把"静默丢弃"变成可观测指标(R-10/R-33)。
		*/
		++mLooperInternalData->mDropSendCount;
		if (shouldLogChannelDiag(mLooperInternalData.get()))
		{
			LogW(TAG,"looper is NOT running,skip msg(%d),dropTotal=" FMT_LONGLONG,
				msg, (ULONGLONG)mLooperInternalData->mDropSendCount);
		}

		//ASSERT(FALSE);
		return 0;
	}

	if (mLooperInternalData->mAttachThread && IsMyselfThread())
	{
		/* 清理stack looper收到的所有BM_NULL消息 */
		AutoLock lock(&mLooperInternalData->mMessageLock);
		auto& msgList = mLooperInternalData->mMessageList;
		while (!msgList.empty())
		{
			tagLoopMessageInternal& msg = msgList.front();
			msgList.pop_front();
			if (msg.mMsg == BM_NULL)
			{
				//int x = 0;
			}
			else
			{
				ASSERT(FALSE);
			}
		}
	}

	/*
	XiongWanPing(qoder) 2026.12.17
	ack用shared_ptr而不是栈变量:等待应答可以超时退出,退出后消息可能还在对端队列里,
	对端稍后仍会写它,共享所有权保证写到的是有效内存(见tagSendAck)。
	mAck默认0而不是-1,原因是app可能把返回值当指针。
	*/
	auto ack = std::make_shared<tagSendAck>();
	tagLoopMessageInternal loopMsg;
	loopMsg.mHandler = handler;
	loopMsg.mMsg = msg;
	loopMsg.mWP = wp;
	loopMsg.mLP = lp;
	loopMsg.mAckObj = ack;

	/*
	注意:
	在主线程调用looper Start()之后马上调用sendMessage时,有可能looper中的mThreadId在_WorkThread中还没初始化，但这不影响结果
	*/

	if (IsCurrentThread())
	{
		return dispatchMessage(loopMsg);
	}

	loopMsg.mWaitAck = true;

	{
		LooperImpl *looper = CurrentLooper();
		if (looper)
		{
			sendMessageHelper(loopMsg, *looper);
			return ack->mDone.load() ? ack->mAck : 0;
		}
	}

	/*
	XiongWanPing(qoder) 2026.12.17 加限频计数, 2026.12.24 换成断言
	原来这段写成 #if defined MSC_VER,宏永远未定义,提示从未生效(R-09)。
	误用面量清楚了就不留观测:断言在 sendMessageHelper 入口,按 mIsStackLooper 判定,
	这样TLS池借出的缓存looper(上面 CurrentLooper() 那条分支)也一起覆盖。
	*/
	_StackLooperSendMessage(loopMsg);
	return ack->mDone.load() ? ack->mAck : 0;
}

void LooperImpl::sendMessageHelper(tagLoopMessageInternal& msg, LooperImpl& looper)
{
	auto ack = msg.mAckObj;
	if (!ack)
	{
		/* 没有应答载体说明调用方不是sendMessage,不该在这里等待 */
		ASSERT(FALSE);
		return;
	}

	/*
	XiongWanPing(qoder) 2026.12.24
	发送侧是stack looper,说明调用方根本不是looper线程(MFC的UI线程就是这种),
	或者只是从TLS池里借了个临时looper。这种等待是框架里唯一"阻塞且不派发"的现场:
	临时队列上没有任何handler,SingleStep排不到外来消息,所以目标looper一旦同步发回本线程,
	环就解不开。真looper线程没这个问题,它在等应答期间照样派发自己队列,环自己塌掉。
	规则:win32线程不得同步等looper的应答,要结果就用postMessage/postRunnable加回调;
	等Event是同一个洞的另一种写法,同样禁止。
	现在全仓还没有looper同步发回win32线程的路径(只有::PostMessage,见iotmainlooper.cpp:1119
	和mfcmainlooper.cpp:42),所以命中这条的暂时只是冻界面;UI线程挂上同步端点之后就是死锁。
	*/
	ASSERT(!looper.mLooperInternalData->mIsStackLooper);

	/*
	记录发送方looper,dispatchMessage应答时要唤醒它(发送方此刻可能正阻塞在自己的getMessage里,
	没有唤醒就只能等到超时)。
	用weak_from_this而不是shared_from_this:前者在对象不是shared_ptr持有时返回空weak_ptr,不会抛异常;
	另外它天然覆盖"发送方是用完即回收的临时looper"这种情况,对象没了就不再唤醒。
	SelfWeak是同一件事的跨工具链写法(gcc5.4没有weak_from_this,详见Handler::SelfWeak)
	*/
	auto sender = std::static_pointer_cast<LooperImpl>(std::shared_ptr<Handler>(looper.SelfWeak().lock()));
	if (sender)
	{
		ack->mSendLooper = sender;
	}
	else
	{
		/*
		XiongWanPing(qoder) 2026.12.17
		原来是ASSERT(FALSE):在单元测试host里一触发就整个进程被杀,后面所有用例都跑不到,
		而这条分支的真实后果只是"这一次拿不到唤醒句柄,发送方靠mWaitCapMs轮询脱身",并不影响正确性。
		所以改成限频告警+计数:观测点保留,但不再打断被测程序。
		这里刻意不解引用looper的任何成员:能走到这个分支本身就说明looper可能已经不是活对象
		(CurrentLooper()是TLS里的遗留裸指针,looper.cpp对这种情况有专门警告),再读它的名字/线程id反而会踩已释放内存。
		*/
		static std::atomic<ULONGLONG> gSendAckNoSenderCount{ 0 };
		static std::atomic<ULONGLONG> gSendAckNoSenderTick{ 0 };
		auto total = ++gSendAckNoSenderCount;
		auto tick = ShellTool::GetTickCount64();
		auto last = gSendAckNoSenderTick.load();
		if (1 == total || tick - last >= 5000)
		{
			gSendAckNoSenderTick = tick;
			LogE(TAG,"sendMessage sender looper=%p is not shared_ptr-owned(TLS leftover?),ack wake-up unavailable(20ms poll fallback),total=" FMT_LONGLONG,
				(void*)&looper, (ULONGLONG)total);
		}
	}

	{
		AutoLock lock(&mLooperInternalData->mMessageLock);
		if (!mLooperInternalData->mLooperRunning)
		{
			/* 入队前最后一刻looper停了:消息确定不会派发,这里丢弃并计数,返回值仍保持0(R-10) */
			++mLooperInternalData->mDropSendCount;
			return;
		}
		mLooperInternalData->mMessageList.push_back(msg);
	}

	PostQueuedCompletionStatus((HANDLE)mLooperHandle);
/*
#ifdef _DEBUG
	string info;
	info = StringTool::Format("%s,msg=%d", __func__, msg.mMsg);
	TickDumper check(info.c_str(), false, 100);
#else
	TickDumper check(__func__, false, 100);
#endif
*/
	/*
	XiongWanPing(qoder) 2026.12.17
	原来的 while(!*msg.mDone) looper.SingleStep(); 没有任何退出条件:
	目标handler把这条消息投递回自己(或级联对发)时会永久挂死,且现场看不出原因(R-11)。
	超时上限默认关闭(见gSendAckTimeoutMs=0),原因是仍有多处sendMessage传的是发送方
	栈上或对象自身的指针(BM_FIND_OBJECT/BM_GET_CHILD传&info、BM_SEND_RUNNABLE_FUNCTIONAL传&fn、
	BM_POST_RUNNABLE传info.get()...),一旦超时放弃等待,发送方栈帧析构后对端再读就是野指针,
	这个风险比死等更难查。所以本轮只观测(慢应答告警),放弃等待留给app显式开启。
	XiongWanPing(qoder) 2026.12.24:BM_ADD_CHILD换成自带保活信封的postMessage,
	BM_CHILD_DTOR和BM_REMOVE_CHILD_WEAKREF换成只带token的postMessage,这三条已经不在名单里了。
	*/
	const UINT cmsTimeout = gSendAckTimeoutMs;
	ULONGLONG tickStart = ShellTool::GetTickCount64();

	/*
	发送方在SingleStep里睡多久由它自己的getMessage决定,没有待办定时器时会睡到无穷。
	等应答期间必须给它一个有限的睡眠上限,否则唤醒一旦丢失(例如发送方looper不是shared_ptr持有,
	weak_ptr拿不到就不再唤醒),发送方永远醒不过来,超时检查和慢应答告警都没机会执行。
	任何退出路径都要恢复原值,不然会永久改变这个looper的等待行为。
	*/
	auto& waitCap = looper.mLooperInternalData->mWaitCapMs;
	const DWORD capSaved = (DWORD)waitCap;
	const DWORD pollCapMs = 20;

	/* 应答超过这个时长说明目标handler把自己阻塞住了(串口等阻塞api最常见),告警一次 */
	const ULONGLONG cmsSlowWarnMs = 2000;
	bool slowWarned = false;

	while (!ack->mDone.load())
	{
		DWORD rest = pollCapMs;
		if (0 != cmsTimeout)
		{
			auto used = ShellTool::GetTickCount64() - tickStart;
			auto remain = (used >= cmsTimeout) ? 1 : (DWORD)(cmsTimeout - (UINT)used);
			if (remain < rest)
			{
				rest = remain;
			}
		}
		waitCap = rest;

		looper.SingleStep();

		auto used = ShellTool::GetTickCount64() - tickStart;
		if (!slowWarned && used >= cmsSlowWarnMs)
		{
			slowWarned = true;
			++looper.mLooperInternalData->mSendAckSlowCount;
			++gSendAckSlowCountTotal;


			/* handler只打指针不打名字,名字属于目标线程的共享数据,这里再读一次会引入新的竞争 */
			if (msg.mMsg != BM_NULL)
			{
				LogW(TAG, "sendMessage wait ack too long=" FMT_LONGLONG "ms(used NOT blocked in OnMessage),msg=%d,handler=%p,targetThread=%u,slowTotal=" FMT_LONGLONG,
					used, msg.mMsg,
					msg.mHandler ? (void*)msg.mHandler.get() : nullptr,
					(unsigned int)mThreadId,
					(ULONGLONG)gSendAckSlowCountTotal);
			}
		}

		if (0 == cmsTimeout)
		{
			continue;
		}

		if (used < cmsTimeout)
		{
			continue;
		}

		waitCap = capSaved;

		/*
		计数落在发送方looper上(this是接收方);
		发送方可能是用完即回收的stack looper,所以同时累加全局计数,保证任何线程都能观测到。
		*/
		++looper.mLooperInternalData->mSendAckTimeoutCount;
		++gSendAckTimeoutCountTotal;

		/* 放弃应答所有权,后续对端的写入落在tagSendAck上,不再碰本线程栈 */
		msg.mAckObj = nullptr;
		LogE(TAG,"sendMessage wait ack timeout=%ums,msg=%d,handler=%p,targetThread=%u,globalTimeoutTotal=" FMT_LONGLONG,
			cmsTimeout, msg.mMsg,
			msg.mHandler ? (void*)msg.mHandler.get() : nullptr,
			(unsigned int)mThreadId,
			(ULONGLONG)gSendAckTimeoutCountTotal);
		return;
	}

	/* 正常拿到应答,恢复本looper原来的等待上限 */
	waitCap = capSaved;
}

int LooperImpl::ProcessTimer(DWORD& cmsDelayNext, ULONGLONG ioIdleTick)
{
	if (mTimerManager == nullptr)
	{
		return -1;
	}

	bool needWait = true;
	auto timerMan = LooperImpl::GetTimerManager();
#if defined _CONFIG_PROFILER

	//避免在下面的timer中修改mEnableProfiler
	const auto enableProfiler = mEnableProfiler;

	ULONGLONG tick = 0;
	if (enableProfiler)
	{
		tick = ShellTool::GetTickCount64();
	}
#endif

	needWait = (timerMan->ProcessTimer(cmsDelayNext, ioIdleTick) == 0);

#if defined _CONFIG_PROFILER
	if (enableProfiler)
	{
		tick = ShellTool::GetTickCount64() - tick;

		if (mEnableProfiler)
		{
			if (tick > mProfiler->timerMaxTick)
			{
				mProfiler->timerMaxTick = tick;
			}

		}
	}
#endif

	if (needWait)
	{
		if (cmsDelayNext != INFINITE)
		{
			cmsDelayNext = MAX(1, cmsDelayNext);/* 发现timer不是很精确,不能恰好等那么长时间，也许可提高精度 */
		}

		ASSERT(cmsDelayNext);//如果为0，会形成busy loop,占用大量cpu
	}

	return needWait ? -1 : 0;
}

shared_ptr<TimerManager> LooperImpl::GetTimerManager()
{
	if (mTimerManager == nullptr)
	{
		mTimerManager = make_shared<TimerManager>();
	}

	return mTimerManager;
}

shared_ptr<Event> LooperImpl::CreateExitEvent_Impl()
{
	auto evt(make_shared<Event>(true, false));
	mLooperInternalData->mExitEvents.push_back(evt);
	return evt;
}

shared_ptr<Event> LooperImpl::CreateExitEvent()
{
	if (IsMyselfThread())
	{
		return CreateExitEvent_Impl();
	}
	else
	{
		tagCreateExitEventInfo info;
		sendMessage(BM_CREATE_EXIT_EVENT, (WPARAM)&info);
		return info.mEvent;
	}
}

bool LooperImpl::CanQuitLooperNow()
{
	ASSERT(mLooperInternalData->mBMQuit);

	auto& events = mLooperInternalData->mExitEvents;
	while (events.size())
	{
#ifdef _MSC_VER
		BOOL waitAll = TRUE;
		HANDLE arr[MAXIMUM_WAIT_OBJECTS];
		if (events.size() <= COUNT_OF(arr))
		{
			for (UINT i = 0; i < events.size(); i++)
			{
				arr[i] = events[i]->operator HANDLE();
			}

			int ret = WaitForMultipleObjects((DWORD)events.size(), arr, waitAll, 0);
			if (ret == WAIT_OBJECT_0)
			{
				events.clear();
				break;
			}
			else
			{
				return false;
			}
		}
		else
		{
			for (UINT i = 0; i < events.size(); i++)
			{
				bool signal = events[i]->Wait(0);
				//LogV(TAG,"events[%d],signal=%d",i,signal);
				if (signal)
				{
				}
				else
				{
					return false;
				}
			}

			events.clear();
		}
#else
		for (UINT i = 0; i < events.size(); i++)
		{
			bool signal = events[i]->Wait(0);
			//LogV(TAG,"events[%d],signal=%d",i,signal);
			if (signal)
			{
			}
			else
			{
				return false;
			}
		}

		events.clear();
#endif
	}

	{
		ULONGLONG tick = mLooperInternalData->mTickStartQuit;
		ULONGLONG tickNow = ShellTool::GetTickCount64();
		int ms = 3000;
		if (tickNow >= tick + ms && tickNow>= mLooperInternalData->mTickDump+ms)
		{
			mLooperInternalData->mTickDump = tickNow;

			LogV(TAG, "after emit quit %d ms,following handlers still alive:", ms);
			mInternalData->Dump(0);//dump which object are still live
		}
	}

	//有未决事务时，应该等到所有事务完结后才能安全退出looper
	auto nc = mInternalData->GetLiveChildrenCount();
	return nc == 0;
}

int LooperImpl::SetOwnerLooper(weak_ptr<Looper> owner)
{
	if (mLooperInternalData->mOwnerLooper.lock())
	{
		ASSERT(FALSE);
		return -1;
	}

	mLooperInternalData->mOwnerLooper = owner;
	return 0;
}

void LooperImpl::CancelRunnableInQueue(shared_ptr<Handler>& handler, shared_ptr<Runnable>& runnable)
{
	if (!IsMyselfThread())
	{
		/* 跨线程取消队列里的Runnable没有意义(消息可能已被取走),维持拒绝但留下痕迹(R-19) */
		++mLooperInternalData->mCrossThreadCancelRejectCount;
		if (shouldLogChannelDiag(mLooperInternalData.get()))
		{
			LogE(TAG,"cross-thread CancelRunnableInQueue rejected,runnable=%p,rejectTotal=" FMT_LONGLONG,
				(void*)runnable.get(), (ULONGLONG)mLooperInternalData->mCrossThreadCancelRejectCount);
		}

		ASSERT(FALSE);
		return;
	}

	{
		AutoLock lock(&mLooperInternalData->mMessageLock);

		auto& items = mLooperInternalData->mMessageList;
		for (auto iter2 = items.begin(); iter2 != items.end();)
		{
			auto iter = iter2++;

			if (iter->mMsg != BM_POST_RUNNABLE
				|| iter->mHandler != handler
				)
			{
				continue;
			}

			auto info = (tagDelayedRunnable*)iter->mWP;
			if (info->mRunnable == runnable)
			{
				items.erase(iter);
				info->mSelfRef = nullptr;

				//可能存在多个，所以要继续遍历
			}
		}
	}

}

shared_ptr<Looper> LooperImpl::GetOwnerLooper()const
{
	return mLooperInternalData->mOwnerLooper.lock();
}

shared_ptr<Event> LooperImpl::GetExitEvent()const
{
	return mLooperInternalData->mExitEvent;
}

int LooperImpl::GetQuitCode()const
{
	return (int)mLooperInternalData->mExitCode;
}

#ifdef _DEBUG
int LooperImpl::mTestState = -1;
void LooperImpl::SetTestState(int state)
{
	LogV(TAG,"%s,state=%d", __func__, state);
	mTestState = state;
}

int LooperImpl::GetTestState()
{
	return mTestState;
}
#endif

}
}
