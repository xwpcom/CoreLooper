#pragma once

#include <atomic>
#include <list>

namespace Bear {
namespace Core
{
class LooperImpl;
struct tagLooperInternalData
{
	tagLooperInternalData(LooperImpl*);
	~tagLooperInternalData();
	void gc();

	LooperImpl			*mLooperImpl=nullptr;
	/*
	XiongWanPing(qoder) 2026.12.17
	这三个量由looper自己的线程写、由任意调用线程读(IsRunning/postMessage/sendMessage都要读),
	原来用普通bool存在数据竞争,读到的值不受保证,改成atomic<bool>后语义与原来一致,只是不再 UB。
	*/
	std::atomic<bool>	mLooperRunning{ false };//looper数量不会很多，所以没有必要用bit field
	std::atomic<bool>	mAttachThread{ false };//不创建_WorkThreadCB线程，而是attach到其他线程中
	std::atomic<bool>	mBMQuit{ false };//是否已收到BM_QUIT消息

	/*
	XiongWanPing(qoder) 2026.12.17
	标记"这是TLS池里借出来的stack looper"。它只在StackLooperSendMessage期间挂到当前线程上,
	没有消息泵、对象树永远是空的,所以不能当作FindObject/_Object的查询根(见LooperImpl::Object)。
	mAttachThread不能用来判断:StartRun()的线程临时looper同样是true。
	*/
	std::atomic<bool>	mIsStackLooper{ false };

	/*
	XiongWanPing(qoder) 2026.12.17
	sendMessage等待应答期间,限制本looper在getMessage里最长睡多少毫秒(0=不限制)。
	没有这个上限时,looper没有待办定时器就会一直睡在IOCP/epoll上,
	应答永远不来就永远醒不过来,超时判断根本没机会执行。
	只在发送方自己的线程读写,所以不需要额外加锁。
	*/
	std::atomic<DWORD>	mWaitCapMs{ 0 };
	std::shared_ptr<Event>	mExitEvent;//退出线程时可触发此事件

	CriticalSection					mMessageLock;
	std::list<tagLoopMessageInternal> 	mMessageList;

	//通道诊断计数,用来把"静默丢消息/静默挂死"变成可观测指标
	//这些计数由任意调用线程累加,所以用atomic,避免并发++产生丢失或撕裂
	std::atomic<ULONGLONG>	mDropPostCount{ 0 };//looper已停,postMessage被丢弃的次数
	std::atomic<ULONGLONG>	mDropSendCount{ 0 };//looper已停,sendMessage被丢弃的次数
	//此量在发送方looper上累加(sendMessageHelper里的this是接收方,所以要显式取发送方)
	std::atomic<ULONGLONG>	mSendAckTimeoutCount{ 0 };//本looper作为发送方时,sendMessage等待应答超时的次数
	//等待应答超过2秒的次数,与是否开启超时无关,用来定位目标handler把发送方卡住了多久
	std::atomic<ULONGLONG>	mSendAckSlowCount{ 0 };
	std::atomic<ULONGLONG>	mCrossThreadTimerRejectCount{ 0 };//跨线程SetTimer/KillTimer被拒绝的次数
	std::atomic<ULONGLONG>	mCrossThreadCancelRejectCount{ 0 };//跨线程CancelRunnableInQueue被拒绝的次数
	std::atomic<ULONGLONG>	mTickDropLog{ 0 };//丢弃日志的限频基准

	std::vector<std::shared_ptr<Event>>	mExitEvents;
	std::weak_ptr<Looper>		mOwnerLooper;
	long						mExitCode = 0;
	long						mTimerCheckQuitLooper = 0;
	ULONGLONG					mTickStartQuit = 0;//用来计算此looper花多久才真正退出
	ULONGLONG					mTickDump= 0;

	//private:
	std::map<void*, std::shared_ptr<Handler>> mDestroyedHandlers;
	long	mTimerGC = 0;
	int		mSeqGC = 0;
	ULONGLONG				mTickGcDiag = 0;//gc diag日志的限频基准(looper线程内使用)
};

}
}
