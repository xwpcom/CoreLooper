#pragma once
#include <atomic>
#include "core/looper/handler.h"

#define _CONFIG_MONITOR_HANDLER	//用来测试object leaks

namespace Bear {
namespace Core
{
using std::unordered_map;
class Loop;
struct tagHandlerInternalData
{
	tagHandlerInternalData(Handler* handler);
	~tagHandlerInternalData();
	
	//什么时候需要调用本接口:
	//当一个object本身没有未决业务的概念，并且其child也可能没有，则需要调用本接口来保活
	//本质是至少采用一个shared_ptr来保活object
	//active object是指有未决业务的对象，并且当所有业务完结时自动销毁
	void SetActiveObject()
	{
		mPassive = false;
	}

	string LOOPER_SAFE GetName()const;
	void LOOPER_SAFE SetName(const string& name);

	long SetTimer(UINT interval);
	void KillTimer(long& timerId);

	virtual long SetTimerEx(UINT interval, shared_ptr<tagTimerExtraInfo> info = nullptr);
	long GetLiveChildrenCount();
	virtual int AddChildHelper(weak_ptr<Handler> child, string name);
	shared_ptr<Handler> FindObject_Impl(const string& url);
	shared_ptr<Handler> GetChild_Impl(LONG_PTR id);
	long GetChildCount()const;
	/*
	XiongWanPing(qoder) 2026.12.17
	M1:形参由Handler*改为token。
	原来跨线程时消息里带的是child的裸指针,而调用点在child自己的析构路径上,
	对端解引用时对象已经死了;换成token之后消息里只有一个数字,不存在悬垂。
	*/
	void RemoveChildWeakRef(long token);
	void RemoveChildWeakRef_Impl(long token);
	virtual void Dump(int level, bool includingChild = true);
	void OnPrepareDestructor();

	/*
	XiongWanPing(qoder) 2026.12.17
	mLooper由Create/AddChild所在线程写,却由任意调用线程读(Handler::sendMessage/postMessage都要读),
	原来直接访问裸成员存在两个问题:一是shared_ptr的读写不是原子的,并发读到半个对象会崩;
	二是拿到指针后对象可能在解引用前销毁。
	现在统一走GetLooper/SetLooper:加锁取一份副本,副本在整个调用期间保活(R-13)。
	mLooper本身不要再被外部直接访问。
	*/
	shared_ptr<Looper> GetLooper()const;
	void SetLooper(shared_ptr<Looper> looper);

	/*
	XiongWanPing(qoder) 2026.12.24
	跨线程AddChild的"先绑定,后注册":检查与写入放在gInternalDataCS里完成,
	和AddChildHelper里的绑定用的是同一把锁,免得两个线程各绑一个looper(后写覆盖前写)。
	只接受全新的普通child(非looper、未Create、未绑定、没在排队),否则返回false,由调用方按原样排队注册。
	*/
	bool TryPreBind(shared_ptr<Looper> parentLooper, DWORD threadId);
	//撤销TryPreBind的效果,仅在mBindPending还置着的时候动手(说明这段绑定是本次AddChild留下的)
	void UndoPreBind();

	shared_ptr<Looper> mLooper;//仅在Create成功之后才有效，否则为nullptr;只能经由GetLooper/SetLooper访问
	mutable CriticalSection mLooperCS;//保护mLooper,粒度比全局gInternalDataCS细,避免热路径send/post互相串行
	Handler* mHandler = nullptr;
	string mObjectName;
	LONGLONG mTickDestroy = 0;//用来计算此handler从收到OnDestroy()到析构的时间

	shared_ptr<Handler> mSelfRef;	//确保在运行时this指针有效,用于looper和被动型object
	/*
	XiongWanPing(qoder) 2026.12.17
	M1:mChildren的键由child裸地址改成本进程单调token(见mRegistryToken)。
	原因:object析构后同一内存会被复用,老child发来的BM_CHILD_DTOR携带地址时会误删同地址的新child,
	下面这段注释原来也承认了这种情况("object析构后可能在同一内存重新创建此object");token永不复用。
	M5:允许重入是框架现状(sendMessageHelper等待应答期间会继续SingleStep派发本队列消息),
	所以这些容器和mObjectName的持锁范围内严禁出现任何能派发消息的调用
	(sendMessage/postMessage/OnCreate/Destroy/Dump),否则一次重入就是非递归锁自死锁;
	迭代容器期间同理不得调用外部代码,需要先取副本再遍历(见Dump和Handler::OnDestroy)。
	*/
	unordered_map<long, weak_ptr<Handler>> mChildren;

	shared_ptr<Handler> mParent;
	LONG_PTR mId = 0;//可用来标记特定handler,或者存放context信息
	long mRegistryToken = 0;//M1:构造时取号,0表示未分配;仅作mChildren的键使用
	bool mPassive : 1;// = true;//被动型object,被动型是指可对外提供服务，但没有未决业务这个概念,需要采用mSelfRef保活
					  //被动型object需要调用AddChild挂在parent上面才能收到BM_DESTROY来销毁
					  //而主动型AddChild是可选的,业务完结时它能自动销毁
	/*
	XiongWanPing(qoder) 2026.12.17
	mCreated/mDestroy由调用线程写(handler.cpp的MarkDestroyed/Destroy),
	由looper线程读(handlerinternaldata.cpp/looper_linux.cpp),位域并发访问是数据竞争;
	改成atomic<bool>后所有读写点无需改动,只是不再有UB(R-13)。
	其余位域只在handler自己的looper线程内使用,保持位域以省内存。
	*/
	std::atomic<bool> mCreated;// = false;//c++11不支持,c++20才支持
	/*
	XiongWanPing(qoder) 2026.12.24
	"注册在路上"标志:跨线程AddChild已经把child绑到parent的looper并把BM_ADD_CHILD排进队列,
	但OnCreate还没跑(mCreated仍为false)。这段窗口里消息通道就该可用:
	后续消息和BM_CREATE排在同一条队列上,FIFO保证派发顺序是先注册后消息。
	由调用线程置位,由looper线程在BM_CREATE里清零;AddChildHelper拒绝或postMessage失败时也清零。
	和mCreated一样用atomic,不用位域。
	*/
	std::atomic<bool> mBindPending;
	bool mOnCreateCalled : 1;//=false
	std::atomic<bool> mDestroy;// = false;
	bool mDestroyMarkCalled : 1;
	bool mOnDestroyCalled : 1;//=false
	bool mIsLooper : 1;// = false;
	bool mMaybeLongBlock : 1;//=false
	bool mTimerIdRewind : 1;//当mNextTimerId回绕后分配新mNextTimerId时要检测冲突
	long mNextTimerId = 0;

	shared_ptr<unordered_map<long, shared_ptr<tagTimerNode>>> mTimerMap;
	long NextTimerId();
	void RemoveAllTimer();

	shared_ptr<TimerManager> mTimerManager;//当设置timer时要引用looper中的TimerManager,是为了保证在析构时TimerManager是有效的
	shared_ptr<unordered_map<string,weak_ptr<Handler>>> mCacheChilds;

#ifdef _CONFIG_MONITOR_HANDLER
	static void DumpAll();
	static int  GetHandlerCount();
	static int fetchHandlerInfo(JsonObject& json);
	static void SetRationalHandlerUpperLimit(int count);

	static CriticalSection gCSBaseHandler;
	static unordered_map<long*, long*> gHandlers;
	static int gRationalHandlerUpperLimit;// 1000;
#endif

	unordered_map<UINT, Handler::PFN_OnMessage> mMessageEntries;
	UINT mNextAllocMessageId = BM_ALLOC_MESSAGE_ID_BASE;
};

}
}
