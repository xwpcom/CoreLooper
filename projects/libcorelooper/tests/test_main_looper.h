#pragma once
#include "core/looper/looper.h"
#include "core/base/shelltool.h"

/*
XiongWanPing(qoder) 2026.12.17
背景:gMainLooper是进程级裸指针(looper.cpp:13)，Looper::SetMainLooper在"已经有人占着"时
会ASSERT(FALSE)并拒绝覆盖(looper.cpp:59-63)，而~Looper只在"自己就是gMainLooper"时才把它清空
(looper.cpp:17-20)。三个条件叠起来，只要有个用例用Start()起了MainLooperBase之后不退出它，
该用例返回后这个对象靠工作线程的自引用一直活着，gMainLooper就被永久占住:
后面每个用例的MainLooperBase构造都注册失败，GetMainLooper()拿到的是"别人的"looper；
等那个别人的looper哪天被释放，gMainLooper就成了悬垂裸指针，再解引用就是C0000005。
CrossLooperCreateHandler单独跑通过、和JniTest同批跑就崩，走的就是这条路。

本类给用例做统一收尾:先让主looper退出，再等它的工作线程真正把对象释放掉
(~Looper会顺手清空gMainLooper)；等不到时兜底清空，确保不把状态带给下一个用例。
*/
class TestMainLooper
{
public:
	//只处理"当前注册着的"那个主looper，没注册过就是空操作，用例可以无条件调用
	static void QuitAndReap(UINT waitMs = 3000)
	{
		auto mainLooper = Bear::Core::Looper::GetMainLooper();
		if (!mainLooper)
		{
			return;
		}

		mainLooper->PostQuitMessage();

		//对象是工作线程自己析构的，析构完才轮得到~Looper把gMainLooper摘掉
		UINT ticked = 0;
		while (Bear::Core::Looper::GetMainLooper() == mainLooper && ticked < waitMs)
		{
			Bear::Core::ShellTool::Sleep(1);
			++ticked;
		}

		//超时说明还有别的引用吊着它，此时对象仍有效，直接置空即可与后续用例解耦
		if (Bear::Core::Looper::GetMainLooper() == mainLooper)
		{
			Bear::Core::Looper::SetMainLooper(nullptr);
		}
	}
};
