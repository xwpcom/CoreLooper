#pragma once
#include "core/looper/loop.h"
#include "core/looper/looperimpl.inl"

namespace Bear {
namespace Core{
class Looper;
struct tagLooperInternalData;
struct tagProfiler;

//XiongWanPing 2016.03.27
//各平台的Looper_XXX基类
class CORE_EXPORT LooperImpl :public Loop
{
	friend class Looper_Windows;
	friend class Looper_Linux;//for pclinux,android and ios
	friend class Looper;
	friend class TimerManager;
	friend struct tagHandlerInternalData;
	friend struct tagLooperInternalData;

	SUPER(Loop)
public:
	LooperImpl();
	virtual ~LooperImpl();
#if defined _CONFIG_PROFILER
	bool profilerEnabled()const
	{
		return mEnableProfiler;
	}
	tagProfiler* profiler()const
	{
		return mProfiler;
	}
#endif

	static LooperImpl *CurrentLooper();
	static void SetCurrentLooper(LooperImpl *);
	static shared_ptr<Handler> Object(const string& url);

	//XiongWanPing(qoder) 2026.12.26 当前调用线程是否win32原生线程:TLS没有looper,或挂着借自池的栈looper(MFC UI线程即此情形).
	//它是looperimpl.cpp同步send断言(!mIsStackLooper)的规则侧公开出口,供Handler::Destroy等为该场景改走有界路径.
	static bool IsStackLooperCaller();

	virtual int Start();//在新创建的线程中运行
	virtual int StartRun();//在当前OS原生线程中直接运行(不能在looper环境中)
	int SetOwnerLooper(std::weak_ptr<Looper> owner);
	std::shared_ptr<Looper> GetOwnerLooper()const;
	virtual std::shared_ptr<Event> CreateExitEvent();

	int SetExitEvent(std::shared_ptr<Event> exitEvent);
	std::shared_ptr<Event> GetExitEvent()const;
	LPVOID GetLooperHandle()const
	{
		auto value = (LPVOID)(LONGLONG)mLooperHandle;
		return (LPVOID)value;
	}
	virtual bool IsQuiting()const;
	bool IsRunning()const;

	bool IsCurrentThread()const
	{
		return mThreadId == ShellTool::GetCurrentThreadId();
	}

	/*
	XiongWanPing(qoder) 2026.12.17
	sendMessage同步等待应答的时间上限,单位ms,默认0表示无限等待(即改动之前的原始行为)。
	超时后放弃等待并返回默认ack(0),同时累加GetSendAckTimeoutCount();
	消息此时可能仍留在对端队列中,稍后仍会被派发,所以只用于兜住死等,不保证副作用不发生。
	默认不开启的原因:FindObject/GetChild这类内部调用把发送方栈上的地址(&info、&url)
	或this作为wparam/lparam传出去,超时放弃后发送方栈帧析构,对端再读就是野指针。
	XiongWanPing(qoder) 2026.12.24:AddChild和~Handler已经改成postMessage,不再携带发送方指针。
	只有确认某条消息的wp/lp不携带发送方拥有的指针时,才针对该场景开启。
	*/
	static void SetSendAckTimeoutMs(UINT ms);
	static UINT GetSendAckTimeoutMs();
	ULONGLONG GetSendAckTimeoutCount()const;
	/* 超时也可能发生在线程临时的stack looper上,那份计数随它回收而消失,所以留一个全局累计值 */
	static ULONGLONG GetGlobalSendAckTimeoutCount();

	/*
	等待应答超过2秒的次数(不管有没有开启超时),用来定位"目标handler把自己阻塞住了"。
	串口等阻塞api在OnMessage里同步调用时,发送方就是被这里卡住的,先计数再决定改不改调用方式。
	*/
	ULONGLONG GetSendAckSlowCount()const;
	static ULONGLONG GetGlobalSendAckSlowCount();

	/*
	本looper的消息通道诊断计数,用于定位"消息被静默丢弃"和"跨线程误用定时器接口"。
	*/
	ULONGLONG GetDropPostCount()const;
	ULONGLONG GetDropSendCount()const;
	ULONGLONG GetCrossThreadTimerRejectCount()const;
	ULONGLONG GetCrossThreadCancelRejectCount()const;

	void LOOPER_SAFE Create(std::shared_ptr<Handler> parent=nullptr);
	virtual void LOOPER_SAFE Destroy();
	virtual int  LOOPER_SAFE PostQuitMessage(long exitCode = 0);
	virtual int GetQuitCode()const;
	virtual ULONGLONG tick()const
	{
		return mLooperTick;
	}
	virtual LRESULT sendMessage(UINT msg, WPARAM wp = NULL, LPARAM lp = NULL);
	virtual LRESULT postMessage(UINT msg, WPARAM wp = NULL, LPARAM lp = NULL);
	virtual LRESULT sendMessage(std::shared_ptr<Handler>handler, UINT msg, WPARAM wp = NULL, LPARAM lp = NULL);
	virtual LRESULT postMessage(std::shared_ptr<Handler>handler, UINT msg, WPARAM wp = NULL, LPARAM lp = NULL);

	virtual void CancelRunnableInQueue(shared_ptr<Handler>& handler,shared_ptr<Runnable>& runnable);

#ifdef _DEBUG
	static int mTestState;
	static void SetTestState(int state);
	static int GetTestState();
#endif

protected:
	virtual long SetTimer(long& timerId, UINT interval);
	virtual void KillTimer(long& timerId);
	virtual long SetTimer(std::shared_ptr<Handler>handler, UINT interval);
	virtual void KillTimer(std::shared_ptr<Handler>handler, long& timerId);

	virtual long SetTimer(Handler *handler, UINT interval);//为了支持在Handler子类的构造函数中能调用SetTimer,构造函数中不能使用shared_from_this()
	virtual void KillTimer(Handler * handler, long& timerId);//为了支持在Handler子类的构造函数中能调用KillTimer

	void sendMessageHelper(tagLoopMessageInternal& msg, LooperImpl& looper);
	virtual bool PostQueuedCompletionStatus(HANDLE handle, DWORD bytes = 0, ULONG_PTR key = 0, LPOVERLAPPED lpOverlapped = 0) = 0;
	virtual void _StackLooperSendMessage(tagLoopMessageInternal& loopMsg) = 0;
	virtual int ProcessTimer(DWORD& cmsDelayNext,ULONGLONG ioIdleTick);

	virtual long SetTimerEx(UINT interval, std::shared_ptr<tagTimerExtraInfo> info = nullptr);
	virtual long SetTimerEx(std::shared_ptr<Handler>handler, UINT interval, std::shared_ptr<tagTimerExtraInfo> info = nullptr);
	virtual long SetTimerEx(Handler *handler, UINT interval, std::shared_ptr<tagTimerExtraInfo> info = nullptr);

	static LPVOID WINAPI _WorkThreadCB(LPVOID p);
	virtual long _WorkThread();

	virtual int StartHelper(bool newThread) = 0;

	virtual int Run();
	virtual void SingleStep();
	virtual int getMessage(tagLoopMessageInternal& msg) = 0;
	virtual LRESULT OnThreadMessage(tagLoopMessageInternal& msg);
	virtual LRESULT dispatchMessage(tagLoopMessageInternal& msg);

	virtual bool CanQuitLooperNow();
	virtual LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp);
	virtual void OnTimer(long timerId);
	virtual void OnBMQuit();
	virtual int Wakeup();

	virtual void OnDestroy();

	virtual std::shared_ptr<Event> CreateExitEvent_Impl();

protected:
	HANDLE	mLooperHandle;
	ULONGLONG mLooperTick=0;
	ULONGLONG mLastIoTick = 0;/* 上次io发生的时间 */
	std::string	mThreadName;

	std::shared_ptr<TimerManager> GetTimerManager();
	std::shared_ptr<TimerManager> mTimerManager;

	std::shared_ptr<tagLooperInternalData> mLooperInternalData;

#if defined _CONFIG_PROFILER
	bool mEnableProfiler = false;
	tagProfiler* mProfiler = nullptr;
#endif
};

//FindObject in current looper
#define _Object(className,url) dynamic_pointer_cast<className>(Looper::Object(url))

//FindObject in main looper
#define _MObject(className,url)  dynamic_pointer_cast<className>(Looper::GetMainLooper()?Looper::GetMainLooper()->FindObject(url):nullptr)


}
}