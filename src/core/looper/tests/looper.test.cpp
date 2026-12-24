#include "stdafx.h"
#include "CppUnitTest.h"
#include <atomic> 
#include <functional>
#include <mutex>  
#include "net/dnslooper.h"
#include "looper/looperimpl.h"

class Demo
{
public:
	void* operator new(size_t) = delete;
};


#ifdef _MSC_VER_DEBUG
#define new DEBUG_NEW
#endif

using namespace std;
using namespace Microsoft::VisualStudio::CppUnitTestFramework;
using namespace Bear::Core;
using namespace Bear::Core::FileSystem;
using namespace Bear::Core::Net;

/*
XiongWanPing 2016~
本单元测试用来测试各种场景，包括正常场景和故意构造的极端调用场景,
以此来保证CoreLooper框架在各种调用场景的稳定性
.每个测试必须能快速进行，以便快速迭代
*/
#include <algorithm>
#include <iostream>
#include <vector>
using namespace std;
static const char* TAG = "Core";

/*
XiongWanPing(qoder) 2026.12.24
跨线程同步sendMessage只能由真looper线程发起:测试线程是win32线程,借的是没有消息泵的
stack looper,这种"阻塞且不派发"的等待框架已经用ASSERT禁掉了。
本类把发送挪到自己的looper线程上(等应答期间照常派发自己队列),测出来的耗时才是
app允许出现的形态;结果存成员,断言由测试线程做——在对端线程抛异常会带崩整个测试宿主。
*/
class AckSenderLooper :public Looper
{
public:
	shared_ptr<Handler> mTarget;
	UINT mMsg = 1234;
	long mUsedMs = -1;
	LRESULT mAck = -1;

protected:
	void OnCreate()
	{
		__super::OnCreate();

		auto tickStart = ShellTool::GetTickCount64();
		mAck = mTarget->sendMessage(mMsg);
		mUsedMs = (long)(ShellTool::GetTickCount64() - tickStart);

		PostQuitMessage();
	}
};

namespace UnitTest
{
TEST_CLASS(Looper_)
{
public:
	TEST_METHOD(dnsLooper)
	{
		class MainLooper :public MainLooperBase
		{
			enum
			{
				BM_DNS_ACK=1,
			};

			long mTimer_parseDns = 0;
			void OnCreate()
			{
				__super::OnCreate();

				SetTimer(mTimer_parseDns, 1);
				DelayExit(5000);
			}

			void OnTimer(long id)
			{
				if (id == mTimer_parseDns)
				{
					auto dnsLooper = _MObject(DnsLooper, "DnsLooper");
					if (!dnsLooper)
					{
						auto looper = make_shared<DnsLooper>();
						AddChild(looper);
						looper->Start();

						dnsLooper = _MObject(DnsLooper, "DnsLooper");
					}

					if (dnsLooper)
					{
						string addr = "163.com";
						dnsLooper->AddRequest(addr, shared_from_this(), BM_DNS_ACK);
					}
					if (dnsLooper)
					{
						string addr = "test.jjyip.com";
						dnsLooper->AddRequest(addr, shared_from_this(), BM_DNS_ACK);
					}
					return;
				}

				__super::OnTimer(id);
			}

			LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp)
			{
				switch (msg)
				{
				case BM_DNS_ACK:
				{
					string dns = (const char*)wp;
					string ip = (const char*)lp;
					LogV(TAG,"%s=[%s]", dns.c_str(), ip.c_str());
					return 0;
				}
				}
				return __super::OnMessage(msg, wp, lp);
			}

		};

		make_shared<MainLooper>()->StartRun();

	}
	TEST_METHOD(mainLooper)
	{
		class MainLooper :public MainLooperBase
		{
			long mTimer_test = 0;
			void OnCreate()
			{
				__super::OnCreate();

				SetTimer(mTimer_test, 100);
			}

			void OnTimer(long id)
			{
				if (id == mTimer_test)
				{
					PostQuitMessage(0);
					return;
				}

				__super::OnTimer(id);
			}

		};

		make_shared<MainLooper>()->StartRun();

	}

	//创建一些looper,测试互发消息
	TEST_METHOD(sendMessage_)
	{
		static int gCount = 20;
		static int gValue = 0;
		/*
		XiongWanPing(qoder) 2026.12.17
		记录超时基线:本用例的链路是"在消息处理里再sendMessage给邻居",最容易触发互等挂死(V-06)。
		改动后如果真挂死,会表现为应答超时,所以这里断言整个过程一次超时都没有发生。
		*/
		auto timeoutBefore = LooperImpl::GetGlobalSendAckTimeoutCount();
		class MainLooper :public MainLooperBase
		{
			enum
			{
				BM_TEST = 1,
				BM_ADD,
			};

			void OnCreate()
			{
				__super::OnCreate();

				class WorkLooper :public Looper
				{
				public:
					void bindBuddy(shared_ptr<WorkLooper> prev, shared_ptr<WorkLooper> next)
					{
						mPrevLooper = prev;
						mNextLooper = next;
					}

				protected:
					LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp)
					{
						switch (msg)
						{
						case BM_TEST:
						{
							gValue++;

							auto id = GetId();

							if (id > 0)
							{
								auto obj = mPrevLooper.lock();
								if (obj)
								{
									obj->sendMessage(BM_ADD);
								}
							}

							auto obj = mNextLooper.lock();
							if (obj)
							{
								obj->sendMessage(BM_TEST);
							}
							return 0;
						}
						case BM_ADD:
						{
							gValue++;

							return 0;
						}
						}
						return __super::OnMessage(msg, wp, lp);
					}

					weak_ptr<WorkLooper> mPrevLooper;
					weak_ptr<WorkLooper> mNextLooper;
				};

				vector<shared_ptr<WorkLooper>> loopers;
				for (int i = 0; i < gCount; i++)
				{
					auto obj = make_shared<WorkLooper>();
					loopers.push_back(obj);

					obj->SetId(i);
					AddChild(obj);
					obj->Start();
				}
				
				for (int i = 0; i < gCount; i++)
				{
					if (i > 0 && i<gCount-1)
					{
						loopers[i]->bindBuddy(loopers[i-1], loopers[i+1]);
					}
					else if(i==0)
					{
						loopers[i]->bindBuddy(nullptr, loopers[i + 1]);
					}
					else if (i == gCount-1)
					{
						loopers[i]->bindBuddy(loopers[i - 1],nullptr);
					}
				}

				loopers[0]->sendMessage(BM_TEST);

				SetTimer(mTimeout,2000);
			}

			long mTimeout = 0;

			void OnTimer(long id)
			{
				if (id == mTimeout)
				{
					LogI(TAG, "gValue = %d",gValue);
					PostQuitMessage();
					return;
				}

				__super::OnTimer(id);
			}

		};

		make_shared<MainLooper>()->StartRun();

		/* 每个looper都收到了BM_TEST,并且没有靠超时脱身 */
		Assert::IsTrue(gValue >= gCount);
		Assert::IsTrue(timeoutBefore == LooperImpl::GetGlobalSendAckTimeoutCount());
	}

	/*
	XiongWanPing(qoder) 2026.12.17
	R-11:sendMessage原来在拿不到应答时会永久死等(处理消息的一方再回发同一条消息时最容易踩到)。
	本用例故意让目标handler阻塞超过应答超时上限,验证发送方能按时返回、计数能看见。
	*/
	TEST_METHOD(sendAckTimeout)
	{
		class SlowLooper :public Looper
		{
		protected:
			LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp)
			{
				if (1234 == msg)
				{
					/* 模拟handler长时间不回话,发送方不该一直等下去 */
					::Sleep(1500);
					return 0;
				}

				return __super::OnMessage(msg, wp, lp);
			}
		};

		const auto cmsOld = LooperImpl::GetSendAckTimeoutMs();
		const auto timeoutBefore = LooperImpl::GetGlobalSendAckTimeoutCount();
		LooperImpl::SetSendAckTimeoutMs(200);

		auto looper = make_shared<SlowLooper>();
		looper->Create(nullptr);
		for (int i = 0; i < 200 && !looper->IsRunning(); i++)
		{
			::Sleep(5);
		}

		auto sender = make_shared<AckSenderLooper>();
		sender->mTarget = looper;
		sender->StartRun();

		LooperImpl::SetSendAckTimeoutMs(cmsOld);

		/* 超时返回而不是挂死:远小于handler的1500ms阻塞 */
		Assert::IsTrue(sender->mUsedMs < 1000);
		/* 超时返回的是默认ack 0,不能是-1(app可能把返回值当指针) */
		Assert::IsTrue(0 == sender->mAck);
		Assert::IsTrue(LooperImpl::GetGlobalSendAckTimeoutCount() > timeoutBefore);

		looper->PostQuitMessage();
	}

	/*
	XiongWanPing(qoder) 2026.12.17
	本轮曾把dispatchMessage里的Wakeup放到发布mDone之前,发送方被唤醒时读到的mDone还是false,
	只能重新睡下去而对端不会再唤醒第二次,于是每次跨线程sendMessage都可能白等到超时上限,
	在BearStudio上表现为界面间隔性卡住数秒(目标handler里跑串口等阻塞api时应答必然落在睡眠期间,
	所以命中率极高)。本用例让目标handler先忙120ms,保证应答一定落在发送方睡眠期间,
	再断言发送方几乎立刻返回:它只依赖唤醒是否可靠,不依赖超时兜底。
	*/
	TEST_METHOD(sendAckLatency)
	{
		class BusyLooper :public Looper
		{
		protected:
			LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp)
			{
				if (1234 == msg)
				{
					::Sleep(120);
					return 7;
				}

				return __super::OnMessage(msg, wp, lp);
			}
		};

		const auto cmsOld = LooperImpl::GetSendAckTimeoutMs();
		const auto timeoutBefore = LooperImpl::GetGlobalSendAckTimeoutCount();
		LooperImpl::SetSendAckTimeoutMs(5000);

		auto looper = make_shared<BusyLooper>();
		looper->Create(nullptr);
		for (int i = 0; i < 200 && !looper->IsRunning(); i++)
		{
			::Sleep(5);
		}

		/* 同步等应答只能由looper线程发起:见AckSenderLooper,等待和唤醒逻辑与线程身份无关 */
		auto sender = make_shared<AckSenderLooper>();
		sender->mTarget = looper;
		sender->StartRun();

		LooperImpl::SetSendAckTimeoutMs(cmsOld);

		/* 目标确实忙了120ms,不可能提前拿到应答 */
		Assert::IsTrue(sender->mUsedMs >= 100);
		/* 靠唤醒拿到真实ack(7)返回,而不是靠超时兜底(超时返回的是默认值0) */
		Assert::IsTrue(7 == sender->mAck);
		/* 唤醒可靠时总耗时≈handler耗时,不会被拖到秒级 */
		Assert::IsTrue(sender->mUsedMs < 1000);
		Assert::IsTrue(timeoutBefore == LooperImpl::GetGlobalSendAckTimeoutCount());

		looper->PostQuitMessage();
	}

	/*
	XiongWanPing(qoder) 2026.12.17
	R-10:向已经停止的looper投递消息原来是静默丢弃且返回0,调用方以为入队成功而放手自引用。
	现在postMessage返回非0并且有计数,sendMessage保持返回0但同样有计数。
	*/
	TEST_METHOD(dropWhenLooperStopped)
	{
		class IdleLooper :public Looper
		{
		};

		auto looper = make_shared<IdleLooper>();
		looper->Create(nullptr);
		Assert::IsTrue(looper->IsRunning());

		looper->PostQuitMessage();

		/* 等looper线程真正把mLooperRunning置false */
		for (int i = 0; i < 200 && looper->IsRunning(); i++)
		{
			::Sleep(10);
		}
		Assert::IsTrue(!looper->IsRunning());

		auto dropPostBefore = looper->GetDropPostCount();
		auto dropSendBefore = looper->GetDropSendCount();

		/* postMessage:非0表示消息没有入队,调用方可以据此保留所有权 */
		Assert::IsTrue(0 != looper->postMessage(1));
		/* sendMessage:为了不破坏app把返回值当指针的用法,仍然返回0,只能靠计数发现丢弃 */
		looper->sendMessage(1);

		Assert::IsTrue(looper->GetDropPostCount() > dropPostBefore);
		Assert::IsTrue(looper->GetDropSendCount() > dropSendBefore);
	}

	/*
	XiongWanPing(qoder) 2026.12.17
	M1:mChildren的键由handler地址换成构造时取号的单调token,这里锁定两点。
	1)同一块内存被"析构后重建"复用时,两个对象的token必然不同。
	  老实现下它们是同一个键,前一个对象迟到的BM_CHILD_DTOR会把后一个从parent表里删掉;
	2)键变更后挂接/按名查找/GetChildren的地址键兼容层都照常工作。
	*/
	TEST_METHOD(childRegistryToken)
	{
		class NameHandler :public Handler
		{
		public:
			NameHandler(const char* name)
			{
				SetObjectName(name);
			}
		};

		long tokenA = 0;
		{
			auto a = make_shared<NameHandler>("A");
			tokenA = a->GetRegistryToken();
			Assert::IsTrue(tokenA > 0);
		}

		{
			/* a已析构,紧接着的分配很可能落在同一块内存上,但token不会重复 */
			auto b = make_shared<NameHandler>("B");
			Assert::IsTrue(tokenA != b->GetRegistryToken());
		}

		class RootLooper :public MainLooperBase
		{
		public:
			bool mFoundBoth = false;
			bool mChildCountOk = false;

		protected:
			void OnCreate()
			{
				__super::OnCreate();

				shared_ptr<NameHandler> x = make_shared<NameHandler>("X");
				shared_ptr<NameHandler> y = make_shared<NameHandler>("Y");
				AddChild(x);
				AddChild(y);

				mFoundBoth = (nullptr != FindObject("X")) && (nullptr != FindObject("Y"));

				/* GetChildren对外仍是地址键(22处调用方只读value),这里验证兼容层能给出活对象 */
				std::unordered_map<long*, std::weak_ptr<Handler>> items;
				GetChildren(items);
				mChildCountOk = (2 == items.size());

				PostQuitMessage();
			}
		};

		auto looper = make_shared<RootLooper>();
		looper->StartRun();

		Assert::IsTrue(looper->mFoundBoth);
		Assert::IsTrue(looper->mChildCountOk);
	}

	/*
	XiongWanPing(qoder) 2026.12.17
	N1:Looper::Object原来在"当前线程没有可用looper"时静默返回nullptr(ASSERT被注释掉了),
	app侧只表现为拿不到对象而查不出原因。现在仍然返回nullptr(语义不变),
	但要确保非looper线程(比如MFC的UI线程)调用它不会崩、不会挂,只是拿不到。
	*/
	TEST_METHOD(objectLookupWithoutLooper)
	{
		/* 本用例跑在test host线程上,它不是looper线程,CurrentLooper()为空 */
		Assert::IsTrue(nullptr == LooperImpl::CurrentLooper());
		Assert::IsTrue(nullptr == LooperImpl::Object("Anything"));
	}

	/*
	XiongWanPing(qoder) 2026.12.17
	URL里"Server[key]"这种段的解析从基类虚函数mapChild改成回调该子对象的FindObject,
	同时BM_FIND_OBJECT也不再绕过virtual。本用例锁定三点:
	1)覆写生效:命中自定义键时返回覆写给出的对象;
	2)回落正常:覆写认不出的键,会退回基类按child名解析,整条URL找不到才返回空;
	3)跨线程路径与同线程路径走的是同一个覆写点(BM_FIND_OBJECT→FindObject→FindObject_Impl)。
	*/
	TEST_METHOD(urlBracketViaFindObject)
	{
		class MappingServer :public Handler
		{
		public:
			std::atomic<int> mOverrideCount{ 0 };
			shared_ptr<Handler> mLeaf;

		protected:
			void OnCreate()
			{
				__super::OnCreate();

				mLeaf = make_shared<Handler>();
				mLeaf->SetObjectName("leaf");
				AddChild(mLeaf);
			}

			shared_ptr<Handler> FindObject(const string& url)
			{
				++mOverrideCount;

				/* 本类的自定义键:命中就返回自己的映射表里的child,否则交回基类 */
				if ("k1" == url)
				{
					return mLeaf;
				}

				return __super::FindObject(url);
			}
		};

		/*
		XiongWanPing(qoder) 2026.12.24
		AddChild改成异步注册之后,调用线程上AddChild刚返回时child还没进mChildren,OnCreate也没跑,
		紧跟着的FindObject一定看不到它。本用例的注册挪到looper自己线程的OnCreate里(同线程AddChild
		仍走同步快速路径,时序确定);查URL则由另一个looper线程发起,这样第3点"跨线程走同一个覆写点"
		的覆盖还在——它靠BM_FIND_OBJECT的同步应答拿结果,发送方是真looper线程,属于框架允许的形态。
		*/
		class WorkLooper :public Looper
		{
		public:
			shared_ptr<MappingServer> mServer;
			atomic<bool> mAttached{ false };

		protected:
			void OnCreate()
			{
				__super::OnCreate();

				mServer = make_shared<MappingServer>();
				/* 同线程AddChild是同步的:返回时BM_CREATE已跑完,mLeaf已就位 */
				AddChild(mServer, "Server");

				mAttached = true;
			}
		};

		/* 查询结果留在成员里,断言由测试线程做——在对端线程抛异常会带崩整个测试宿主 */
		class QueryLooper :public Looper
		{
		public:
			shared_ptr<Handler> mRoot;
			shared_ptr<MappingServer> mServer;
			bool mHitLeaf = false;
			bool mHitIsLeaf = false;
			int mOverrideCount = 0;
			bool mNoSuchKeyNull = false;
			bool mPlainNameFound = false;

		protected:
			void OnCreate()
			{
				__super::OnCreate();

				/* 1)命中自定义键 */
				auto hit = mRoot->FindObject("Server[k1]");
				mHitLeaf = (nullptr != hit);
				mHitIsLeaf = (hit == mServer->mLeaf);
				mOverrideCount = mServer->mOverrideCount.load();

				/* 2)覆写认不出→退回基类按名解析,整条URL无匹配则返回空 */
				mNoSuchKeyNull = (nullptr == mRoot->FindObject("Server[nosuchkey]"));

				/* 3)不带方括号的常规URL不受影响 */
				mPlainNameFound = (nullptr != mRoot->FindObject("Server"));

				PostQuitMessage();
			}
		};

		auto looper = make_shared<WorkLooper>();
		looper->Start();

		/* 等注册在looper线程上落地,再跨线程查,免得撞上BM_CREATE还没跑的窗口 */
		for (int i = 0; i < 200 && !looper->mAttached.load(); i++)
		{
			::Sleep(5);
		}
		Assert::IsTrue(looper->mAttached.load());

		auto query = make_shared<QueryLooper>();
		query->mRoot = looper;
		query->mServer = looper->mServer;
		query->StartRun();

		Assert::IsTrue(query->mHitLeaf);
		Assert::IsTrue(query->mHitIsLeaf);
		Assert::IsTrue(query->mOverrideCount > 0);
		Assert::IsTrue(query->mNoSuchKeyNull);
		Assert::IsTrue(query->mPlainNameFound);

		looper->PostQuitMessage();
	}
};

}
