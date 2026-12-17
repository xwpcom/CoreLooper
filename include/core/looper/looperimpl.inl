#pragma once

#include <atomic>
#include <memory>

namespace Bear {

namespace Core
{
class Handler;
class LooperImpl;

/*
XiongWanPing(qoder) 2026.12.17
sendMessage的应答载体。

为什么从"裸栈指针"改为shared_ptr持有:
1.等待应答现在允许超时退出,退出时消息可能仍留在对端队列中,
  若应答方之后再写*ptr就是写已失效的栈内存;
  改为shared_ptr后发送方与队列各持一份,谁最后用谁负责,写不到悬垂内存。
2.mDone跨线程读写,必须是原子量,否则发送方可能永远看不到应答(编译器可 hoist)。
3.mSendLooper是发送方所在线程的looper,应答方调用它Wakeup时它可能已析构,
  改为weak_ptr以保证过期后自动跳过。
*/
struct tagSendAck
{
	tagSendAck()
	{
		mDone = false;
		mAck = 0;
	}

	std::atomic<bool> mDone;
	LRESULT mAck = 0;/* 默认不能为-1,原因是app可能把返回值当指针 */
	std::weak_ptr<LooperImpl> mSendLooper;
};

//tagLoopMessageInternal供内部实现时使用,后面再做成对外界不可见的
struct tagLoopMessageInternal :public tagLoopMessage
{
	friend class LooperImpl;
	friend class Looper_Windows;
	friend class Looper_Linux;

	tagLoopMessageInternal()
	{
	}

protected:
	/*
	非空表示这是一条需要同步应答的sendMessage消息,
	原来的 bool* mDone / LRESULT* mAck / LooperImpl* mSendLooper 三个裸指针已合并到此对象
	*/
	std::shared_ptr<tagSendAck> mAckObj;
	bool	mWaitAck=false;
};

/*
XiongWanPing(qoder) 2026.12.17
M3:删除tagSetKillTimerInfo。它是"跨线程SetTimer/KillTimer走消息通道"这个想法留下的结构体,
但对应的BM_SET_TIMER/BM_KILL_TIMER消息和派发分支从未实现,全仓除自身构造函数外零引用。
跨线程定时器的现状仍是LooperImpl里直接拒绝并计数(mCrossThreadTimerRejectCount),
要做那条异步通道时再重新设计,不要留一半。
*/

struct tagDelayedMessageInfo
{
	tagDelayedMessageInfo()
	{
		handler = nullptr;
		delayMS = 0;
		msg = 0;
		wp = 0;
		lp = 0;
	}

	std::shared_ptr<Handler>handler;
	UINT		delayMS;
	UINT		msg;
	WPARAM		wp;
	LPARAM		lp;
};
}
}