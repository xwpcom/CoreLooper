#include "stdafx.h"
#include "handlerinternaldata.h"
#include "looperinternaldata.h"
#include "looper.h"
#include "core/looper/teststate.h"

using namespace std;

namespace Bear {
namespace Core
{

tagLooperInternalData::tagLooperInternalData(LooperImpl* looper)
{
	mLooperImpl = looper;
	mBMQuit = false;
	mLooperRunning = false;
	mAttachThread = false;
}

tagLooperInternalData::~tagLooperInternalData()
{

}
//清除过时的Handlers
//检测机制:
//用weak_ptr引用mDestroyedHandlers中缓存的shared_ptr
//清除mDestroyedHandlers中的shared_ptr
//然后检查weak_ptr.lock(),如果lock为null表示handler已析构，否则要重新添加到mDestroyedHandlers中
void tagLooperInternalData::gc()
{
	//ASSERT(IsMyselfThread());
	++mSeqGC;
	//XiongWanPing(qoder) 2026.12.25
	//诊断:gc对use_count!=1的条目每轮直接跳过且不留痕迹(OnPrepareDestructor的
	//still alive告警只覆盖lock成功的路径),被外部强引用钉住的handler因此完全不可见。
	//这里收集被跳过的条目,每轮GC把最老的几个名字/use_count打出来,用于定位泄漏持有者。
	std::vector<std::string> stuckNames;
	std::vector<LONGLONG> stuckTicks;
	std::vector<long> stuckRefs;
	LONGLONG tickNowGc = ShellTool::GetTickCount64();

	auto& items = mDestroyedHandlers;
	for (auto iter = items.begin(); iter != items.end();)
	{
		weak_ptr<Handler> handler = iter->second;
		{
			void *key = iter->first;
			{
				auto item = iter;
				++iter;

				if (item->second.use_count() != 1)//这里有其他looper有竞争也没有关系，下面的lock会最终判断
				{
					stuckNames.push_back(item->second->GetObjectName());
					stuckTicks.push_back((LONGLONG)item->second->mInternalData->mTickDestroy);
					stuckRefs.push_back((long)item->second.use_count());
					continue;
				}
			}

			//XiongWanPing 2018.07.27
			//这里有竞争关系，可能导致在其他thread中析构handler,描述如下:
			//当上面的use_count=1时运行到此，然后cpu切换到另一thread,在另一thread中weakptr lock得到shared_ptr
			//然后切换到本thread执行items[key] = nullptr;
			//然后再切换到另一thread析构shared_ptr才再切回到本thread
			//感觉这种时序只在理论上存在，实际上基本不会遇到
			//用test state故意构造时序
#ifdef _CONFIG_TEST_CROSS_LOOPER_WEAK_PTR_LOCK
			LooperImpl::SetTestState(eTestState_0);

			//让TestLooper weak_ptr.lock()
			//然后在TestLooper中SetTestState(eTestState_1)
			while (LooperImpl::GetTestState() == eTestState_0)
			{
				ShellTool::Sleep(1);
			}
#endif
			
			auto handlerData = items[key]->mInternalData;//保证handler data在原生looper中析构
			items[key] = nullptr;//如果没有外部引用，此时handler会析构

#ifdef _CONFIG_TEST_CROSS_LOOPER_WEAK_PTR_LOCK
			LooperImpl::SetTestState(eTestState_2);
			while (LooperImpl::GetTestState() == eTestState_2)
			{
				ShellTool::Sleep(1);
			}
#endif
			auto obj = handler.lock();
			if (obj)
			{
				//有外部引用
				items[key] = obj;
				obj->OnPrepareDestructor();
			}
			else
			{
				//handler已析构
				items.erase(key);
				handlerData->mHandler = nullptr;
				handlerData->RemoveAllTimer();//显式清除所有timer
			}
		}
	}

	if (!stuckNames.empty())
	{
		//按销毁时刻从早到晚挑最老的5个(条目量级为百,插入排序足够)
		int top[5];
		int topN = 0;
		for (int i = 0; i < (int)stuckNames.size(); ++i)
		{
			if (topN < 5)
			{
				int j = topN++;
				while (j > 0 && stuckTicks[i] < stuckTicks[top[j - 1]]) { top[j] = top[j - 1]; --j; }
				top[j] = i;
			}
			else if (stuckTicks[i] < stuckTicks[top[4]])
			{
				int j = 4;
				while (j > 0 && stuckTicks[i] < stuckTicks[top[j - 1]]) { top[j] = top[j - 1]; --j; }
				top[j] = i;
			}
		}
		//限频:刚销毁的短命连接(在途IO/等对端关闭)2分钟内都能自己释放,不值得刷屏;
		//只有卡了120秒以上的才算异常,且同一looper每分钟最多一条
		LONGLONG oldestAgeMs = -1;
		for (int k = 0; k < topN; ++k)
		{
			int i = top[k];
			if (stuckTicks[i] > 0)
			{
				auto age = tickNowGc - stuckTicks[i];
				if (oldestAgeMs < 0 || age > oldestAgeMs) oldestAgeMs = age;
			}
			else
			{
				oldestAgeMs = 0x7fffffffffffffffLL;//无销毁时刻的按可疑处理
				break;
			}
		}
		if (oldestAgeMs >= 120 * 1000 && tickNowGc - mTickGcDiag >= 60 * 1000)
		{
			mTickGcDiag = tickNowGc;
			std::string detail;
			char buf[256];
			for (int k = 0; k < topN; ++k)
			{
				int i = top[k];
				if (stuckTicks[i] > 0)
					_snprintf(buf, sizeof(buf), " %s:age=%llds,refs=%ld;", stuckNames[i].c_str(), (tickNowGc - stuckTicks[i]) / 1000, stuckRefs[i]);
				else
					_snprintf(buf, sizeof(buf), " %s:age=?,refs=%ld;", stuckNames[i].c_str(), stuckRefs[i]);
				detail += buf;
			}
			LogV("LooperImpl", "gc diag:this=%p,thread=%s,destroyed=%d,pinned=%d,oldest:[%s]",
				mLooperImpl, mLooperImpl->mThreadName.c_str(),
				(int)items.size(), (int)stuckNames.size(), detail.c_str());
		}
	}

	//DW("this=%p,gc size=%d",this, items.size());
	if (items.size() == 0)
	{
		mLooperImpl->KillTimer(mTimerGC);
		mSeqGC = 0;
	}
}


}
}
