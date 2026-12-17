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

namespace UnitTest
{
TEST_CLASS(Looper_)
{
public:
	TEST_METHOD(dnsLooper)
	{
		class MainLooper :public MainLooper_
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
		class MainLooper :public MainLooper_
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
		class MainLooper :public MainLooper_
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

		auto tickStart = ShellTool::GetTickCount64();
		auto ret = looper->sendMessage(1234);
		auto usedMs = (long)(ShellTool::GetTickCount64() - tickStart);

		LooperImpl::SetSendAckTimeoutMs(cmsOld);

		/* 超时返回而不是挂死:远小于handler的1500ms阻塞 */
		Assert::IsTrue(usedMs < 1000);
		/* 超时返回的是默认ack 0,不能是-1(app可能把返回值当指针) */
		Assert::IsTrue(0 == ret);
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

		/* 从非looper线程同步发一条,走的正是app主线程那条等待路径 */
		auto tickStart = ShellTool::GetTickCount64();
		auto ret = looper->sendMessage(1234);
		auto usedMs = (long)(ShellTool::GetTickCount64() - tickStart);

		LooperImpl::SetSendAckTimeoutMs(cmsOld);

		/* 目标确实忙了120ms,不可能提前拿到应答 */
		Assert::IsTrue(usedMs >= 100);
		/* 靠唤醒拿到真实ack(7)返回,而不是靠超时兜底(超时返回的是默认值0) */
		Assert::IsTrue(7 == ret);
		/* 唤醒可靠时总耗时≈handler耗时,不会被拖到秒级 */
		Assert::IsTrue(usedMs < 1000);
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
};

}
