#include "stdafx.h"
#include "include/MFCTabCtrlEx.h"
BEGIN_MESSAGE_MAP(CMFCTabCtrlEx, CMFCTabCtrl)
	//ON_WM_CONTEXTMENU()
	ON_WM_MOUSEMOVE()
END_MESSAGE_MAP()

//拖tab换序的防回弹,说明见头文件。就地inline的话DLL不导出,所以放这儿
void CMFCTabCtrlEx::OnMouseMove(UINT nFlags, CPoint pt)
{
	int nActiveBefore = m_iActiveTab;
	bool bVeto = false;

	if (!m_bReadyToDetach)
	{
		mSwapBackTo = -1;//不在拖动中,封锁状态留着会咬到下一次拖动
		CMFCTabCtrl::OnMouseMove(nFlags, pt);
		return;
	}

	CPoint ptHit = pt;
	int nHit = GetTabFromPoint(ptHit);
	bool bArmed = false;
	if (nHit == m_iActiveTab)
	{
		bArmed = true;
		CRect rcBack;
		//被拖tab的矩形压着上一格一截,那段虽然判给活动tab,但光标其实还在上一格的地盘里,
		//得真正移出它的矩形才算"回来"。用PtInRect而不是比x:向左拖时上一格在被拖tab右边,
		//只比x就永远解不了锁,后面再也换不动
		if (mSwapBackTo >= 0 && GetTabRect(mSwapBackTo, rcBack))
		{
			bArmed = !rcBack.PtInRect(pt);
		}
	}
	else if (nHit >= 0 && nHit == mSwapBackTo)
	{
		bVeto = true;
	}

	if (bArmed)
	{
		mSwapBackTo = -1;
	}

	if (bVeto)
	{
		EnableTabSwap(FALSE);//只关这一次判定,基类走"在行区内,什么都不做"那条分支
	}

	CMFCTabCtrl::OnMouseMove(nFlags, pt);

	if (bVeto)
	{
		EnableTabSwap(TRUE);
	}

	if (m_iActiveTab != nActiveBefore)
	{
		mSwapBackTo = nActiveBefore;//记住被拖tab刚离开的那一格
	}
}


