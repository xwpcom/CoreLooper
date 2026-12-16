#include "stdafx.h"
#include "serialport_windows.h"
#include <devguid.h>
#include <setupapi.h>
#pragma comment(lib, "Setupapi.lib")

namespace Bear {
namespace Core {
using namespace FileSystem;
static const char* TAG = "SerialPort";

//PTP_SIMPLE_CALLBACK约定是__stdcall,lambda(__cdecl)不能直接转
static VOID __stdcall CloseHandleOnWorker(PTP_CALLBACK_INSTANCE, PVOID ctx)
{
	CloseHandle((HANDLE)ctx);
}

SerialPort_Windows::SerialPort_Windows()
{
	SetObjectName("SerialPort_Windows");
	//DV("%s,this=%p", __func__, this);
	mDataTimeout = 0;
	mOutbox.SetBufferSize(4 * 1024, 8 * 1024);
	mOutbox.PrepareBuf(4096);
}

SerialPort_Windows::~SerialPort_Windows()
{
	//DV("%s,this=%p", __func__, this);
}

void SerialPort_Windows::OnCreate()
{
	__super::OnCreate();

	ASSERT(mFile == INVALID_HANDLE_VALUE);

	USES_CONVERSION;
	auto name = A2T(mDeviceName.c_str());
	//DV("%s", mDeviceName.c_str());
	if (mDeviceName.empty())
	{
		Destroy();
		return;
	}
	
	LogV(TAG, "open %s#begin", mDeviceName.c_str());
	auto t = GetTickCount64();
	mFile = ::CreateFile(name,
		GENERIC_READ | GENERIC_WRITE,
		0,
		0,
		OPEN_EXISTING,
		FILE_FLAG_OVERLAPPED,
		0);
	t = GetTickCount64()-t;
	LogV(TAG, "open %s,handler=%p,time=%lld ms", mDeviceName.c_str(),mFile,t);
	if (mFile == INVALID_HANDLE_VALUE)
	{
		if (mDeviceName != "\\\\.\\")
		{
			LogD(TAG, "fail open[%s]", mDeviceName.c_str());
		}
#ifndef _MSC_VER
		ASSERT(FALSE);
#endif
		// Display error
		Destroy();
		return;
	}

	LogV(TAG,"open serial ok:%s", mDeviceName.c_str());

/*
	//调试串口的技巧:把正常和不正常的所有配置都dump到文件，进行比较，看哪里有区别
	{
		string folder = "d:/test/good/";

		COMMCONFIG config = {0};
		DWORD bytes = sizeof(config);
		config.dwSize = sizeof(config);
		BOOL ok=GetCommConfig(mFile, &config,&bytes);
		ASSERT(ok);

		File::Dump(&config, sizeof(config), folder+"config.bin");

		DWORD mask = 0;
		ok&=GetCommMask(mFile, &mask);
		ASSERT(ok);
		File::Dump(&mask, sizeof(mask), folder + "mask.bin");

		DWORD status = 0;
		ok &= GetCommModemStatus(mFile, &status);
		ASSERT(ok);
		File::Dump(&status, sizeof(status), folder + "status.bin");

		COMMPROP prop = {0};
		ok &= GetCommProperties(mFile, &prop);
		ASSERT(ok);
		File::Dump(&prop, sizeof(prop), folder + "prop.bin");

		DCB dcb = {0};
		dcb.DCBlength = sizeof(dcb);
		ok &= GetCommState(mFile, &dcb);
		ASSERT(ok);
		File::Dump(&dcb, sizeof(dcb), folder + "dcb.bin");

		COMMTIMEOUTS timeout = {0};
		ok &= GetCommTimeouts(mFile, &timeout);
		ASSERT(ok);
		File::Dump(&timeout, sizeof(timeout), folder + "timeout.bin");

		//GetDefaultCommConfig
	}
	//*/

	{
		ByteBuffer box;
		BOOL ok = TRUE;

		if (1)
		{
			DCB dcb = { 0 };
			dcb.DCBlength = sizeof(dcb);
			if (!GetCommState(mFile, &dcb))
			{
				//拿不到当前dcb时dcb还是全0,后面SetCommState会把口配成无效值,
				//上层却收到"打开成功";这里直接判定失败,句柄交给Destroy回收
				LogW(TAG, "GetCommState fail,err=%d,device=%s", GetLastError(), mDeviceName.c_str());
				Destroy();
				return;
			}

			//SetCommMask(mFile, EV_CTS | EV_DSR|0xFFFF);

			dcb.BaudRate = mBaudRate;// mBaudRate;// 9600; 
			dcb.ByteSize = 8;//8; 
			dcb.Parity = NOPARITY;
			dcb.StopBits = ONESTOPBIT;
			dcb.fBinary = TRUE;
			dcb.fParity = FALSE;

			ok&= SetCommState(mFile, &dcb);
			if (!ok)
			{
				//部分虚拟串口会拒绝参数,不当硬失败只记日志
				LogW(TAG, "SetCommState fail,err=%d,device=%s", GetLastError(), mDeviceName.c_str());
			}

		}
		
		/*
		string folder = "d:/test/good/";

		{
			File::ReadFile(folder + "config.bin", box);
			COMMCONFIG *config = (COMMCONFIG *)box.GetDataPointer();
			DWORD bytes = sizeof(config);
			//config.dwSize = sizeof(config);
			ok = SetCommConfig(mFile, config, bytes);
			ASSERT(ok);
		}

		{
			File::ReadFile(folder + "mask.bin", box);
			DWORD *mask = (DWORD*)box.GetDataPointer();
			ok &= SetCommMask(mFile, *mask);
			ASSERT(ok);
		}


		//File::ReadFile(folder + "status.bin",box);
		//DWORD *status = (DWORD*)box.GetDataPointer();
		//ok &= GetCommModemStatus(mFile, status);
		//ASSERT(ok);

		//COMMPROP prop = { 0 };
		//ok &= GetCommProperties(mFile, &prop);
		//ASSERT(ok);
		//File::Dump(&prop, sizeof(prop), folder + "prop.bin");

		{
			File::ReadFile(folder + "dcb.bin", box);
			DCB *dcb = (DCB *)box.GetDataPointer();
			ok &= SetCommState(mFile, dcb);
			ASSERT(ok);
		}
		
		{
			File::ReadFile(folder + "timeout.bin", box);
			COMMTIMEOUTS *timeout = (COMMTIMEOUTS *)box.GetDataPointer();
			ok &= SetCommTimeouts(mFile, timeout);
			ASSERT(ok);
		}
		*/

		//重插id读卡器后SerialPort_Windows读不到数据,要用securecrt等其他串口工具使用一次串口，然后才能读到
		//花了很长时间才找到关键在于timeout默认数据全部为0,要设置一下才能工作正常
		//在使用其他串口设备时，没有这个问题,SerialPort_Windows能直接读到数据
		COMMTIMEOUTS timeout = {0};
		timeout.ReadIntervalTimeout = 5;
		timeout.WriteTotalTimeoutConstant = 0x1388;
		ok &= SetCommTimeouts(mFile, &timeout);
	}


	{
		IoContext& context = mIoContextSend;
		context.mSocketType = false;
		context.mType = IoContextType_Send;
		context.mSock = (SOCKET)mFile;
		context.mByteBuffer.PrepareBuf(4 * 1024);
		context.mBaseClient = dynamic_pointer_cast<IocpObject>(shared_from_this());
	}

	{
		IoContext& context = mIoContextRecv;
		context.mSocketType = false;
		context.mType = IoContextType_Recv;
		context.mSock = (SOCKET)mFile;
		context.mByteBuffer.PrepareBuf(4 * 1024);
		context.mBaseClient = dynamic_pointer_cast<IocpObject>(shared_from_this());
	}

	auto iocp = (HANDLE)Looper::CurrentLooper()->GetLooperHandle();
	HANDLE handle = CreateIoCompletionPort(mFile, iocp, (ULONG_PTR)(IocpObject*)this, 0);
	ASSERT(handle == iocp);
	mIoContextRecv.PostRecv();
}

int SerialPort_Windows::Open()
{
	return -1;
}

void SerialPort_Windows::OnDestroy()
{
	//DV("%s,this=%p", __func__,this);
	Close();
	//OnDestroy可能在IOCP派发之外被触发,给未归还的句柄最后一次回收机会
	TryFinishClose();
	__super::OnDestroy();
}

void SerialPort_Windows::OnTimer(long timerId)
{
	if (timerId == mTimer_close)
	{
		//兜底:驱动不配合(拔线假死)时完成包不会来,交给线程池去CloseHandle
		//当前looper绝不自愈,卡死的那条线程由工作线程吞掉
		if (mPendingCloseHandle != INVALID_HANDLE_VALUE
			&& GetTickCount64() >= mCloseDeadlineTick)
		{
			auto h = mPendingCloseHandle;
			if (TrySubmitThreadpoolCallback(CloseHandleOnWorker, (PVOID)h, nullptr))
			{
				LogW(TAG, "serial close deferred to threadpool,handle=%p", h);
				mPendingCloseHandle = INVALID_HANDLE_VALUE;
				KillTimer(mTimer_close);

				//句柄已交给工作线程,完成包不能再指望它归还自引用,否则退出照样卡
				if (mIoContextRecv.mBusying)
				{
					mIoContextRecv.mBusying = false;
					PostDispose(mIoContextRecv.mBaseClient);
				}
				if (mIoContextSend.mBusying)
				{
					mIoContextSend.mBusying = false;
					PostDispose(mIoContextSend.mBaseClient);
				}
			}
			//提交失败则下个节拍再试
			return;
		}
		return;
	}
	__super::OnTimer(timerId);
}

int SerialPort_Windows::Connect(Bundle& info)
{
	return -1;
}

void SerialPort_Windows::Close()
{
	//DV("%s", __func__);
	mClosed = true;

	ASSERT(IsMyselfThread());

	bool needFireEvent = false;
	if (mFile != INVALID_HANDLE_VALUE)
	{
		//重叠读还挂在驱动上时直接CloseHandle,调用线程会被钉进内核等IRP返回,
		//拔线假死时这条IRP永不完成,整个looper连带进程都杀不掉(BearStudio僵死根因)。
		//正确顺序:先CancelIoEx(非阻塞)通知驱动中止,再把句柄挂起,等完成包到齐后回收。
		if (mIoContextRecv.mBusying || mIoContextSend.mBusying)
		{
			CancelIoEx(mFile, nullptr);
		}
		mPendingCloseHandle = mFile;
		mFile = INVALID_HANDLE_VALUE;
		needFireEvent = true;

		//给驱动1秒归还完成包,超时走线程池兜底
		mCloseDeadlineTick = GetTickCount64() + 1000;
		SetTimer(mTimer_close, 200);
	}

	//未在途的io不会再有完成包,必须在这里主动归还自引用。
	//mBaseClient是对象指向自己的shared_ptr,不还则child永不消亡,
	//MainLooper的CanQuitLooperNow()会一直等这个串口
	if (!mIoContextSend.mBusying)
	{
		PostDispose(mIoContextSend.mBaseClient);
	}
	if (!mIoContextRecv.mBusying)
	{
		PostDispose(mIoContextRecv.mBaseClient);
	}

	if (needFireEvent)
	{
		TryFinishClose();
		OnClose();
	}

	__super::Close();
}

//未决事务清零才真正归还句柄;句柄已交给线程池兜底时这里无事可做
void SerialPort_Windows::TryFinishClose()
{
	if (mPendingCloseHandle == INVALID_HANDLE_VALUE)
	{
		return;
	}
	if (mIoContextRecv.mBusying || mIoContextSend.mBusying)
	{
		return;
	}
	CloseHandle(mPendingCloseHandle);
	LogV(TAG, "serial handle released after io drained");
	mPendingCloseHandle = INVALID_HANDLE_VALUE;
	KillTimer(mTimer_close);
}

int SerialPort_Windows::Send(LPVOID data, int dataLen)
{
	ASSERT(IsMyselfThread());

	int freeSize = mOutbox.GetFreeSize();
	int bytes = MIN(dataLen, freeSize);
	int ret = mOutbox.Write(data, bytes);

	if (ret > 0 && !mIoContextSend.mBusying)
	{
		int ack = SendOutBox();
		if (ack)
		{
			Close();
			return 0;
		}
	}

	return ret;
}

int SerialPort_Windows::Receive(LPVOID buf, int bufLen)
{
	ASSERT(buf);

	int bytes = MIN(mInbox.GetActualDataLength(), bufLen);
	if (bytes > 0)
	{
		memcpy(buf, mInbox.GetDataPointer(), bytes);
		mInbox.Eat(bytes);

		if (!mIoContextRecv.mBusying)
		{
			int freeBytes = mInbox.GetTailFreeSize();
			if (freeBytes == 0)
			{
				mInbox.MoveToHead();
			}

			freeBytes = mInbox.GetTailFreeSize();
			ASSERT(freeBytes > 0);
			if (mIoContextRecv.PostRecv(freeBytes))
			{
				Close();
			}
		}
		return bytes;
	}
	else if (mFile == INVALID_HANDLE_VALUE)
	{
		return 0;
	}

	return -1;
}

int SerialPort_Windows::OnConnect(long handle, Bundle* extraInfo)
{
	return -1;
}

void SerialPort_Windows::OnReceive()
{
	SignalOnReceive(this);
}

void SerialPort_Windows::OnSend()
{
	SignalOnSend(this);
}

void SerialPort_Windows::OnClose()
{
	if (mSignalCloseHasFired)
	{
		return;
	}

	bool busying = (mIoContextRecv.mBusying || mIoContextSend.mBusying);
	if (busying)
	{
		mSingalClosePending = true;
		return;
	}

	mSingalClosePending = false;
	mSignalCloseHasFired = true;
	SignalOnClose(this);
}

int SerialPort_Windows::DispatchIoContext(IoContext *context, DWORD bytes)
{
	auto objThis = shared_from_this();//确保在DispatchIoContext执行期间不被删除

	switch (context->mType)
	{
	case IoContextType_Recv:
	{
		int ret = OnRecv(context, bytes);
		break;
	}
	case IoContextType_Send:
	{
		OnSendDone(context, bytes);
		break;
	}
	default:
	{
		ASSERT(FALSE);
		break;
	}
	}

	if (mSingalClosePending)
	{
		OnClose();
	}

	return 0;
}

int SerialPort_Windows::OnRecv(IoContext *context, DWORD bytes)
{
	//last error要在函数第一句取:中间任何API调用都会覆盖它,
	//等到bytes==0分支再取,拿到的可能已经不是这次完成的状态码
	DWORD lastError = GetLastError();

	ASSERT(context == &this->mIoContextRecv);

	context->mBusying = false;
	bool repost = false;
	if (bytes > 0)
	{
		UpdateRecvTick();

		int ret = mInbox.Write((LPBYTE)context->mByteBuffer.GetDataPointer(), bytes);
		mInbox.MakeSureEndWithNull();

#ifdef _DEBUGx
		auto tag = "COM15";
		if (mDeviceName.find(tag)!=string::npos)
		{
			static int idx = 0;
			++idx;
			char buf[1024] = { 0 };
			StringTool::ByteToHexChar(mInbox.data(), mInbox.bytes(), buf, sizeof(buf));
			LogI(tag, "recv[%04d].bytes=%d,hex=%s(%s)", idx, bytes, buf, mInbox.data());
		}
#endif

		if (ret != bytes)
		{
			ASSERT(FALSE);//todo
		}
	}
	else if (bytes == 0)
	{
		auto error = lastError;
		{
			static int idx = -1;
			++idx;
			//DV("[%04d].error=%d", idx,error);
		}
		if (error != ERROR_SUCCESS && error != ERROR_IO_PENDING && error!= WAIT_TIMEOUT)
		{
			Close();
		}
		
	}

	OnReceive();

	if (!mClosed && !context->mBusying)
	{
		context->PostRecv();
	}

	if (!context->mBusying)
	{
		//DV("no recv serial port any more");
		//PostDispose只解决对象寿命,句柄归还在TryFinishClose里
		PostDispose(context->mBaseClient);
	}
	TryFinishClose();

	return 0;
}

int SerialPort_Windows::OnSendDone(IoContext *context, DWORD bytes)
{
	context->mBusying = false;
	context->mByteBuffer.clear();

	UpdateSendTick();

	if (mFile == INVALID_HANDLE_VALUE)
	{
		context->mSock = INVALID_SOCKET;
		PostDispose(context->mBaseClient);
		TryFinishClose();
		return 0;
	}
	else
	{
		bool full = (mOutbox.GetFreeSize() == 0);
		if (!full)
		{
			OnSend();
		}

		if (!mOutbox.IsEmpty() && !mIoContextSend.mBusying)
		{
			int ret = SendOutBox();
			if (ret)
			{
			return -1;
			}
		}
	}

	return 0;
}

int SerialPort_Windows::SendOutBox()
{
	if (mFile == INVALID_HANDLE_VALUE)
	{
		return -1;
	}

	ASSERT(!mIoContextSend.mBusying);
	ASSERT(mIoContextSend.mByteBuffer.IsEmpty());
	ASSERT(!mOutbox.IsEmpty());

	int ret = mIoContextSend.mByteBuffer.Write(mOutbox.GetDataPointer(), mOutbox.GetActualDataLength());
	if (ret > 0)
	{
		int ack = mIoContextSend.PostSend();
		if (ack)
		{
			Close();
			return -1;
		}

		mOutbox.Eat(ret);
		return 0;
	}

	return -1;
}

void SerialPort_Windows::GetDevices(vector<tagSerialPort>& items)
{
	vector<string> friendlyNames;
	{
		/*
		SetupDiEnumDeviceInfo返回的字符串如下:
		Printer Port (LPT1)
		Communications Port (COM1)
		Prolific USB-to-Serial Comm Port (COM9)
		Prolific USB-to-Serial Comm Port (COM10)
		Prolific USB-to-Serial Comm Port (COM4)
		返回的设备可能不存在
		*/
		HDEVINFO hDevInfo = SetupDiGetClassDevs(&GUID_DEVCLASS_PORTS, NULL, NULL, 0);

		if (hDevInfo)
		{
			SP_DEVINFO_DATA SpDevInfo = { sizeof(SP_DEVINFO_DATA) };
			for (DWORD iDevIndex = 0; SetupDiEnumDeviceInfo(hDevInfo, iDevIndex, &SpDevInfo); iDevIndex++)
			{
				char szName[512] = { 0 };
				if (SetupDiGetDeviceRegistryPropertyA(hDevInfo, &SpDevInfo, SPDRP_FRIENDLYNAME,
					NULL, (PBYTE)szName, sizeof(szName), NULL))
				{
					//DV("%s", szName);
					friendlyNames.push_back(szName);
				}
			}

			SetupDiDestroyDeviceInfoList(hDevInfo);
		}
	}

	HKEY hKey;
	auto ret = ::RegOpenKeyEx(HKEY_LOCAL_MACHINE, _T("Hardware\\DeviceMap\\SerialComm"),
		NULL, KEY_READ, &hKey);
	if (ERROR_SUCCESS != ret)
	{
		LogW(TAG,"fail enum serial port,ret=%d", ret);
		return;
	}

	int   i = 0;
	TCHAR  RegKeyName[128], SerialPortName[128];
	DWORD  dwLong, dwSize;
	while (TRUE)
	{
		dwLong = dwSize = sizeof(RegKeyName);
		if (ERROR_NO_MORE_ITEMS == ::RegEnumValue(hKey, i, RegKeyName, &dwLong, NULL, NULL, (PUCHAR)SerialPortName, &dwSize))//枚举串口   
		{
			break;
		}
		//if (!memcmp(RegKeyName, "\\Device\\", 8))//过滤虚拟串口
		{
			//LogW(TAG,"%s", SerialPortName);   //SerialPortName就是串口名字
			USES_CONVERSION;

			tagSerialPort item;
			item.com = T2A(SerialPortName);
			{
				for (auto iter = friendlyNames.begin(); iter != friendlyNames.end(); ++iter)
				{
					auto key = " (" + item.com + ")";
					if (iter->find(key) != -1)
					{
						item.name = *iter;
						StringTool::Replace(item.name, key, "");
					}
				}
			}
			if (item.name.empty())
			{
				item.name = T2A(RegKeyName);
			}

			//LogW(TAG,"%s", item.name.c_str());
			items.push_back(item);
		}
		i++;
	}

	RegCloseKey(hKey);
}

int SerialPort_Windows::SetBaudRate(int rate)
{
	mBaudRate = rate;
	if (mFile != INVALID_HANDLE_VALUE)
	{
		DCB dcb = { 0 };
		dcb.DCBlength = sizeof(dcb);
		auto ok = GetCommState(mFile, &dcb);

		//SetCommMask(mFile, EV_CTS | EV_DSR|0xFFFF);

		dcb.BaudRate = mBaudRate;// mBaudRate;// 9600; 
		dcb.ByteSize = 8;//8; 
		dcb.Parity = NOPARITY;
		dcb.StopBits = ONESTOPBIT;
		dcb.fBinary = TRUE;
		dcb.fParity = FALSE;

		ok &= SetCommState(mFile, &dcb);
		int x = 0;
	}

	return 0;
}



}
}
