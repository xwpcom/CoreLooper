#pragma once
#include <map>
#include <unordered_map>
#include "core/base/sigslot.h"
#include "core/base/object.h"
#include "core/looper/procnode.h"
#include <functional>
#include "json/ArduinoJson.h"

namespace Bear {
namespace Core
{

using std::list;
using std::string;
using std::map;
using std::unordered_map;
using std::vector;
using std::shared_ptr;
using std::make_shared;
using std::weak_ptr;
using std::enable_shared_from_this;
using std::dynamic_pointer_cast;
using namespace ArduinoJson;
struct tagHandlerInternalData;
#define CHILD_NODE_NAME "Child"

enum eCoreMessage
{
	//app自定义的message建议从0开始,必须<BM_ALLOC_MESSAGE_ID_BASE

	BM_ALLOC_MESSAGE_ID_BASE = 10000,//由Handler::AllocMessageId分配的id起点
	
	//corelooper框架内部使用或保留>=BM_NULL的message
	BM_NULL = 1000000,
	BM_CREATE,			//主动调用Create()或AddChild时触发
	BM_DESTROY,			//调用Destroy()时触发
	BM_CHILD_DTOR,

	//only for debug#begin
	BM_DUMP= BM_NULL+1000,
	BM_DUMP_ALL,
	BM_DUMP_PROC_DATA,
	//only for debug#end
};

//仿android Runnable命名
class Runnable :public enable_shared_from_this<Runnable>
{
public:
	virtual ~Runnable() {}

	virtual void Run() = 0;
};

//仿android message
class Message:public Object
{
public:
	LONGLONG	what = 0;
	LONG_PTR	arg1 = 0;
	LONG_PTR	arg2 = 0;
	shared_ptr<Bundle> mBundle;
	shared_ptr<Object> mObject;
};

typedef function<void()> TaskEntry;

class TaskRunnable :public Runnable
{
	void Run()
	{
		mTask();
	}
public:
	TaskEntry mTask;
};


struct tagDelayedRunnable;
struct tagTimerExtraInfo;
struct tagTimerNode;
class Handler;
class Loop;
class TimerManager;

struct tagAutoObject
{
public:
	virtual ~tagAutoObject() {}
	virtual void clear() {}
};

template<class T>
struct tagPostDisposeInfo :public tagAutoObject
{
	virtual ~tagPostDisposeInfo()
	{
		//DV("%s,this=%p",__func__,this);
	}

	void clear()
	{
		mSelfRef = nullptr;
	}

	shared_ptr<tagPostDisposeInfo> mSelfRef;
	shared_ptr<T> mSmartPtr;

};

#define _CONFIG_HANDLER_PROC

#ifdef _CONFIG_HANDLER_PROC
//要同步static char levels[] = { '.','.','V','D','I','W','E','A', };
enum
{
	eLogMin = 2,
	eLogV = 2,//数值和android上的对应
	eLogD,
	eLogI,
	eLogW,
	eLogE,
	eLogA,//ASSERT
	eLogMax = eLogA,
};

#ifdef _MSC_VER
#define vsnprintf _vsnprintf
#endif

#endif

//约定:
//采用LOOPER_SAFE修饰的接口可以安全的跨looper调用
//没有采用LOOPER_SAFE修饰的接口，不保证跨looper安全调用，应该只在handler所在looper里调用
#define LOOPER_SAFE	//表示handler创建后接口是跨looper安全的

//XiongWanPing 2016.01.21
class CORE_EXPORT Handler :public Object
	, public enable_shared_from_this<Handler>
	, public sigslot::has_slots<>
#ifdef _CONFIG_HANDLER_PROC
	, public IProcDataGetter
	, public IProcDataSetter
#endif
{
	friend class Looper;
	friend class LooperImpl;
	friend class Looper_Windows;
	friend class Looper_Linux;
	friend class TimerManager;
	friend struct tagHandlerInternalData;
	friend struct tagLooperInternalData;
	friend class SmartTlsLooper;
	friend class SmartTlsLooper_Linux;
public:
	Handler();
	virtual ~Handler();
	static int totalCount();
	static int fetchHandlerInfo(JsonObject& json);
	LOOPER_SAFE virtual ULONGLONG memoryUsed();
	virtual void LOOPER_SAFE Create(shared_ptr<Handler> parent);
	virtual void LOOPER_SAFE Destroy();

	//关于下面几个函数命名风格的说明
	//win32 api存在SendMessage,
	//在looper中向windows窗口调用SendMessage时可导致死锁(原因和解决方法详见CoreLooper用户手册)
	//为了便于在代码中发现错误调用windows SendMessage,采用sendMessage来区分,并且对SendMessage做了拦截处理
	//为了和sendMessage风格统一，联系比较紧密的几个api也采用此风格来命名
	//除此之外，都应该采用ThisStyle风格

#ifdef _MSC_VER
	/*
	Looper内部没有处理win32 message,和win32 thread互相send message时容易死锁,所以强烈建议使用PostMessage
	可能的死锁场景:
	win32Thread调用looper::sendMessage发消息给looper,此时win32Thread阻塞在looper::sendMessage()里面
	looper在处理消息时调用win32::SendMessage给win32Thread,但此时win32Thread所在的looper::sendMessage()没法再响应消息，造成死锁
	win32Thread和win32Thread之间互相调用SendMessage对发消息,looper和looper之间互相调用sendMessage对发消息，都不会造成死锁
	win32Thread和looper仅在同一消息处理中互相对发消息才会死锁，如果只有其中一方发消息，另一方可直接处理消息(即不需要对发消息)时，也不会死锁
	问题的根源在于:
	当looperThread调用win32::SendMessage时会完全阻塞等待win32线程响应消息，此时looperThread没法再响应新的looper消息
	如果恰在此时,win32Thread又调用looper::sendMessage,就会导致死锁
	可能的解决办法:待研究
	借助一个HelperLooper线程来调用win32::SendMessage,而win32决不会向此HelperLooper直接发送消息,此方法只能缓解一次对发消息，没法处理多次级联对发
	*/
	LRESULT SendMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
	{
		//本函数用来拦截误调用win32 SendMessage,但没法拦截::SendMessage
		LogW("Handler","In order to avoid potential deadlock,please use PostMessage to win32 thread");
		ASSERT(FALSE);
		return -1;
	}
#endif

	//windows style
	virtual LRESULT LOOPER_SAFE sendMessage(UINT msg, WPARAM wp = NULL, LPARAM lp = NULL);
	virtual LRESULT LOOPER_SAFE postMessage(UINT msg, WPARAM wp = NULL, LPARAM lp = NULL);

	//android style
	virtual LRESULT LOOPER_SAFE sendRunnable(shared_ptr<Runnable> obj);
	virtual LRESULT LOOPER_SAFE postRunnable(shared_ptr<Runnable> obj);
	virtual LRESULT LOOPER_SAFE postDelayedRunnable(shared_ptr<Runnable> obj, UINT ms);
	virtual void    LOOPER_SAFE cancelRunnable(shared_ptr<Runnable> obj);
	virtual LRESULT LOOPER_SAFE sendMessage(shared_ptr<Message> message);
	virtual LRESULT LOOPER_SAFE postMessage(shared_ptr<Message> message);
	//CoreLooper can implement all features of Android.Handler if necessary

	//lambda+functional
	virtual LRESULT LOOPER_SAFE sendRunnable(const std::function<void()>& fn);
	virtual LOOPER_SAFE void postRunnable(TaskEntry t,UINT ms=0)
	{
		return post(t,ms);
	}
	virtual LOOPER_SAFE void post(TaskEntry t, UINT ms = 0);
	bool LOOPER_SAFE IsMyselfThread()const
	{
		DWORD tid = ShellTool::GetCurrentThreadId();
		return mThreadId == tid;
	}

	virtual long SetTimer(long& timerId, UINT interval);
	virtual void KillTimer(long& timerId);

	//延迟清除对象，可避免提前清除当前调用栈中还在引用的对象
	template<class T> void LOOPER_SAFE PostDispose(shared_ptr<T> & sp)
	{
		if (!IsCreated())
		{
			LogW("Handler","fail %s", __func__);
			return;
		}
		if (!sp)
		{
			return;
		}

		auto obj = dynamic_pointer_cast<Handler>(sp);
		if (obj)
		{
			if (obj->IsDestroyed())
			{
				//do nothing
			}
			else
			{
				obj->MarkDestroyed();
				obj->sendMessage(BM_DESTROY);
			}
		}

		auto info = make_shared<tagPostDisposeInfo<T>>();
		info->mSelfRef = info;
		info->mSmartPtr.swap(sp);
		auto ret=PostDisposeHelper((WPARAM)info.get());
		if (ret)
		{
			/*
			XiongWanPing(qoder) 2026.12.17
			延迟销毁没排上(looper已停或handler未Create),原来只是放弃自引用,
			对象在此处立刻析构,而当前调用栈里可能还有裸指针指向它(R-40)。
			现在把所有权还给调用方的sp,由调用方的作用域决定何时销毁,既不泄漏也不会提前析构。
			*/
			info->mSmartPtr.swap(sp);
			info->mSelfRef = nullptr;
		}
	}

	/*
	XiongWanPing(qoder) 2026.12.24
	跨线程时注册是异步的:BM_ADD_CHILD排进parent的消息队列,调用方不等它完成。
	为了不让"AddChild之后紧接着就用"的既有写法失效,绑定(mThreadId+looper)在调用线程就地做好,
	所以之后对child的post/send都能入队,并且FIFO保证它们排在BM_CREATE(也就是OnCreate)之后派发。
	仍然不能假定已生效的是:parent的mChildren里能查到它(FindObject/GetChild找不到)、OnCreate已经跑过、
	SetTimer已可用。这些要么放进同一个postRunnable里,要么等child的OnCreate自己往下走。
	同线程调用行为不变,仍然是立即生效。
	*/
	virtual int LOOPER_SAFE AddChild(weak_ptr<Handler> child, string name = "");
	shared_ptr<Handler> LOOPER_SAFE GetParent()const;
	string LOOPER_SAFE GetUrl()const;
	virtual LONG_PTR LOOPER_SAFE GetId()const;
	virtual void LOOPER_SAFE SetId(LONG_PTR id);

	static Loop *GetCurrentLooper();
	string LOOPER_SAFE GetObjectName()const;
	void LOOPER_SAFE SetObjectName(const string& name);

	bool LOOPER_SAFE IsLooper()const;
	virtual shared_ptr<Handler> LOOPER_SAFE FindObject(const string& url);
	virtual shared_ptr<Handler> LOOPER_SAFE GetChild(LONG_PTR id);

	/*
	XiongWanPing(qoder) 2026.12.17
	M1:本对象在parent注册表(mChildren)里的键。构造时取号,进程内单调递增,永不复用,
	所以它比对象地址更适合做身份标识(地址会被"析构后同地址重建"复用);诊断日志也用它。
	*/
	long LOOPER_SAFE GetRegistryToken()const;
	/*
	XiongWanPing(qoder) 2026.12.17
	删除mapChild:URL里"某对象[自定义键]"的解析改为回调该对象的FindObject
	(FindObject本来就是"在本对象之下按相对url找"的语义,且已是virtual),
	基类不再为少数子类单开一个虚接口。
	*/
	/*
	XiongWanPing(qoder) 2026.12.17
	M2:删除RegisterShortcut/Shortcut/_Shortcut。维护代码中已无任何调用点
	(唯一使用者是不再维护的projects.oem/libvideophone),而RegisterShortcut跨线程时
	把发送方栈上的name和obj两个指针一起传出去,是内部同步send里风险最高的一处。
	需要"按名字找一个对象"时用AddChild(child,"name") + FindObject/_Object即可。
	*/

	//可能阻塞很长时间,比如在looper中调用p2p api
	virtual bool LOOPER_SAFE MaybeLongBlock()const;

#ifdef _CONFIG_HANDLER_PROC

	//flags为eProcDataFlag,可|多个标志
	template<class T> int BindProcData(T& value, std::string name, std::string desc = "", DWORD flags = PDF_READ)
	{
		ASSERT(IsMyselfThread());

		if (name == CHILD_NODE_NAME)//不要重名
		{
			ASSERT(FALSE);
			return -1;
		}

		if (!mProcNode)
		{
			mProcNode = make_shared<ProcNode>();
		}

		weak_ptr<IProcDataGetter>	getter;
		weak_ptr<IProcDataSetter>	setter;

		if (flags & PDF_GETTER)
		{
			getter = dynamic_pointer_cast<IProcDataGetter>(shared_from_this());
		}

		if (flags & PDF_SETTER)
		{
			setter = dynamic_pointer_cast<IProcDataSetter>(shared_from_this());;
		}

		int ret = mProcNode->Bind(name, value, desc, flags, getter, setter);
		return ret;
	}

	int OnProcDataGetter(const std::string& name, std::string& desc);

	int OnProcDataSetter(std::string name, int value);
	int OnProcDataSetter(std::string name, bool value);
	int OnProcDataSetter(std::string name, BYTE value);
	int OnProcDataSetter(std::string name, std::string value);
	int OnProcDataSetter(std::string name, WORD value);
	int OnProcDataSetter(std::string name, DWORD value);
	int OnProcDataSetter(std::string name, double value);
	int OnProcDataSetter(std::string name, LONGLONG value);
	int OnProcDataSetter(std::string name, ULONGLONG value);

	virtual void DumpProcData(std::string& xml, DWORD flags = 0);

#endif

protected:
	/*
	XiongWanPing(qoder) 2026.12.19
	取自身的weak_ptr。C++17才有weak_from_this,t21/t31用的gcc5.4(mips)没有,
	而且那代libstdc++把观测指针放在基类private里,派生类也够不着。
	这里不能直接换成shared_from_this:栈上临时looper不是shared_ptr持有的,
	对这种对象调shared_from_this会抛bad_weak_ptr,而weak_from_this只是返回空。
	所以老工具链走try/catch兜住,语义对齐"取不到就当空";新工具链仍用weak_from_this,无异常开销。
	*/
	std::weak_ptr<Handler> SelfWeak()
	{
#if defined(__cpp_lib_enable_shared_from_this) && (__cpp_lib_enable_shared_from_this >= 201603L)
		return weak_from_this();
#else
		try
		{
			return std::weak_ptr<Handler>(shared_from_this());
		}
		catch (...)
		{
			return std::weak_ptr<Handler>();
		}
#endif
	}

	void *operator new(size_t) = delete; //disable new,please use make_shared
	typedef LRESULT(Handler::*PFN_OnMessage)(WPARAM wp, LPARAM lp);

#ifdef _CONFIG_HANDLER_PROC
	std::shared_ptr<ProcNode> mProcNode;
#endif

	UINT AllocMessageId();
	int BindMessageEx_(UINT msg, PFN_OnMessage entry);
	UINT BindMessage_(PFN_OnMessage entry);
#define BindMessage(entry) BindMessage_((PFN_OnMessage)entry)
#define BindMessageEx(msg,entry) BindMessageEx_(msg, (PFN_OnMessage)entry)

	virtual bool IsCreated()const;
	/*
	XiongWanPing(qoder) 2026.12.24
	消息通道可否投递:已Create,或跨线程AddChild已受理(注册还在队列里排队)。
	仅用于post/send这类消息接口,Create/Destroy/FindObject这些要求对象已活着的仍用IsCreated()。
	*/
	bool IsMessageChannelReady()const;
	virtual bool IsDestroyed()const;
	void MarkDestroyed();
	void GetChildren(unordered_map<long*, weak_ptr<Handler>>& items);
	LPVOID GetLooperHandle();

	virtual shared_ptr<Handler> GetChild(const string& name, Handler *afterHandler = nullptr);
	DWORD GetThreadId()const
	{
		return mThreadId;
	}

	virtual LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp);
	virtual void beforeCreate();
	virtual void OnCreate();
	virtual void afterCreate();
	virtual void OnDestroy();
	virtual void OnTimer(long /*timerId*/) {}

	//主动直接调用OnTimer,并且不影响框架对OnTimer的调度
	virtual void PerformTimer(long timerId) { OnTimer(timerId); }

	virtual void HandleMessage(shared_ptr<Message> obj);

	virtual void OnPrepareDestructor();

	DWORD mThreadId = 0;
	shared_ptr<tagHandlerInternalData> mInternalData;
	virtual ULONGLONG memoryUsed_impl();
private:
	Handler & operator=(Handler& src);
	Handler(const Handler&);

	int PostDisposeHelper(WPARAM wp);
};

#ifdef _DEBUG
//only for debug,maybe not thread safe,so DO NOT use it in release version
class CORE_EXPORT HandlerDebug
{
public:
	static void DumpAll();
};
#endif

#define SMART_CAST(cls) dynamic_pointer_cast<cls>(shared_from_this())

}
}