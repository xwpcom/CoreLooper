#pragma once
//XiongWanPing 2016.10.12
enum
{
	WM_TAB_SWAPED	=	(WM_USER+300),//
	WM_TAB_CHANGE_ACTIVE_TAB,
//	WM_TAB_CONTEXT_MENU,
};
class WIN_CLASS CMFCTabCtrlEx :public CMFCTabCtrl
{
public:
	void SwapTabs(int nFisrtTabID, int nSecondTabID)
	{
		//DV("SwapTabs(%d,%d)", nFisrtTabID, nSecondTabID);
		__super::SwapTabs(nFisrtTabID, nSecondTabID);

		GetParent()->PostMessage(WM_TAB_SWAPED, (WPARAM)GetSafeHwnd(),MAKELPARAM(nFisrtTabID, nSecondTabID));
	}

	virtual void OnChangeTabs()
	{
		//DW("%s", __func__);
		__super::OnChangeTabs();
	}

	virtual void FireChangeActiveTab(int nNewTab)
	{
		//DW("%s,nNewTab=%d", __func__, nNewTab);
		GetParent()->PostMessage(WM_TAB_CHANGE_ACTIVE_TAB, (WPARAM)GetSafeHwnd(), (LPARAM)nNewTab);
		__super::FireChangeActiveTab(nNewTab);
	}

	//XiongWanPing 2026.12.20 拖tab换序的防回弹层。
	//CMFCTabCtrl相邻tab矩形互相叠约13px,而GetTabFromPoint对VS2005/圆角样式先判活动tab
	//(afxtabctrl.cpp:2854)。换完序后,系统里没派发完的旧鼠标事件常把光标顶回刚被换走的那一格,
	//基类顺着又把它换回去,两个tab宽度不同时就来回跳。挪鼠标没用:处理消息时SetCursorPos会被
	//随后派发的硬件输入覆盖,下一次报的又是手的真实位置。所以改成方向迟滞——记住被拖tab刚离开
	//的下标,挡住这次"换回",直到光标真正移出那一格的矩形才解锁
	//写在.CPP里而不是就地inline:类内inline的非虚函数在DLL里不会被emit,导出表就没有它,
	//外面(CConsoleTabCtrl::OnMouseMove)调__super会撞LNK2019
	afx_msg void OnMouseMove(UINT nFlags, CPoint pt);

	DECLARE_MESSAGE_MAP()
	//afx_msg void OnContextMenu(CWnd* /*pWnd*/, CPoint /*point*/);

protected:
	//被拖tab刚离开的那一格,-1表示没在封锁。用下标不用tab id,换序后下标才指得准
	int mSwapBackTo = -1;
};
