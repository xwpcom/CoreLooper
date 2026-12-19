#include "stdafx.h"
#include "tcpserver_windows.h"
#include "net/tcpserver.h"
#include "net/tcpclient.h"
#include "looper/looper.h"
#include "../../core/looper/handlerinternaldata.h"
#include "profiler.h"

#ifdef _CONFIG_OPENSSL
#include "Util/SSLBox.h"
#include <openssl/pem.h>
#include <openssl/pkcs12.h>
#include <openssl/x509.h>
#include <openssl/asn1.h>
using namespace toolkit;
#endif


#ifdef _MSC_VER_DEBUG
#define new DEBUG_NEW
#endif

using namespace std;

namespace Bear {
namespace Core
{
namespace Net {
static const char* TAG = "TcpServer_Windows";

TcpServer_Windows::TcpServer_Windows()
{
	mInternalData->SetActiveObject();
	SetObjectName("TcpServer_Windows");

	mIocp = INVALID_HANDLE_VALUE;
	mSocket = INVALID_SOCKET;
	mPort = 0;
}

TcpServer_Windows::~TcpServer_Windows()
{
	SockTool::CLOSE_SOCKET(mSocket);

	//DV("%s", __func__);
}

int TcpServer_Windows::StartServer(int port)
{
	if (!IsCreated())
	{
		/* 
		如果不加限制,下面的代码会有memory leak
		最简单的办法是强制要求Create()然后才能StartServer
		{
			auto obj = make_shared<TcpServer>();
			obj->StartServer(8081);
		}
		*/

		//Looper::CurrentLooper()->AddChild(shared_from_this());
		LogW(TAG,"%s fail,please call Create() and try again",__func__);
		ASSERT(FALSE);
		return -1;
	}


	if (mIocp != INVALID_HANDLE_VALUE)
	{
		ASSERT(FALSE);
		return -1;
	}

	auto sock = WSASocket(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED);
	SockTool::ReuseAddr(sock);

	SOCKADDR_IN addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.S_un.S_addr = INADDR_ANY;// inet_addr("127.0.0.1");
	addr.sin_port = htons(port);//use port 0 for auto allocate port
	int ret = ::bind(sock, (LPSOCKADDR)&addr, sizeof(addr));
	if (ret)
	{
		LogW(TAG,"fail to StartServer(port=%d)", port);
		ASSERT(FALSE);

		SockTool::CAutoClose ac(&sock);
		return ret;
	}

	HANDLE hIocp = (HANDLE)Looper::CurrentLooper()->GetLooperHandle();
	ASSERT(hIocp);
	CreateIoCompletionPort((HANDLE)sock, hIocp, (ULONG_PTR)(IocpObject*)this, 0);

	ASSERT(mSocket == INVALID_SOCKET);
	mIocp = hIocp;
	mSocket = sock;

	//BindProcData(mPort, "port");

	if (port == 0)
	{
		struct sockaddr_in sa;
		socklen_t saLen = sizeof(sa);
		if (0 == getsockname(mSocket, (struct sockaddr *)&sa, &saLen))
		{
			port = ntohs(sa.sin_port);
		}
	}

	mPort = port;

	ret = listen(mSocket, 200);
	ASSERT(ret == 0);

	{
		//typedef int socklen_t;
		struct sockaddr_in ClientAddr;
		socklen_t ClientAddrLen = sizeof(ClientAddr);
		if (0 == getsockname(mSocket, (struct sockaddr *)&ClientAddr, &ClientAddrLen))
		{
			//DV("port=%d", ntohs(ClientAddr.sin_port));
			int x = 0;
		}
	}

	if (mAcceptEx == NULL)
	{
		ASSERT(mGetAcceptExSockAddrs == NULL);

		GUID GuidAcceptEx = WSAID_ACCEPTEX;
		GUID GuidGetAcceptExSockAddrs = WSAID_GETACCEPTEXSOCKADDRS;

		DWORD dwBytes = 0;
		ret = WSAIoctl(mSocket, SIO_GET_EXTENSION_FUNCTION_POINTER, &GuidAcceptEx, sizeof(GuidAcceptEx), &mAcceptEx,
			sizeof(mAcceptEx), &dwBytes, NULL, NULL);
		ASSERT(ret == 0);

		ret = WSAIoctl(mSocket, SIO_GET_EXTENSION_FUNCTION_POINTER, &GuidGetAcceptExSockAddrs,
			sizeof(GuidGetAcceptExSockAddrs), &mGetAcceptExSockAddrs, sizeof(mGetAcceptExSockAddrs),
			&dwBytes, NULL, NULL);

		for (int i = 0; i < 2; i++)
		{
			IoContext *context = new IoContext;//Stop()后返回accept失败时delete
			ret = PostAccept(context);
			if (ret == 0)
			{
				//每个成功投递的IoContext仅需要引用一次
				context->mBaseServer = dynamic_pointer_cast<TcpServer>(shared_from_this());
			}
			else
			{
				delete context;
				context = NULL;
				break;
			}
		}
	}

	return 0;
}

int TcpServer_Windows::PostAccept(IoContext *ioContext)
{
	ioContext->mByteBuffer.PrepareBuf(64);

	DWORD dwBytes = 0;
	ioContext->mType = IoContextType_Accept;
	ioContext->mSock = WSASocket(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED);
	BOOL ok = mAcceptEx(
		mSocket,
		ioContext->mSock,
		ioContext->mByteBuffer.GetNewDataPointer(),
		0,
		sizeof(SOCKADDR_IN) + 16,
		sizeof(SOCKADDR_IN) + 16,
		&dwBytes,
		&(ioContext->mOV)
	);
	if (!ok)
	{
		if (WSA_IO_PENDING != WSAGetLastError())
		{
			LogW(TAG,"lpfnAcceptEx failed with error code: %d/n", WSAGetLastError());

			return -1;
		}
	}

	return 0;
}

int TcpServer_Windows::DispatchIoContext(IoContext *context, DWORD bytes)
{
	auto objThis = shared_from_this();//确保在DispatchIoContext执行期间不被删除

	IoContextType type = context->mType;
	switch (type)
	{
	case IoContextType_Accept:
		bool postAgain = false;
		int ret = OnAccept(context->mSock);

#if defined _CONFIG_PROFILER
		if (Looper::CurrentLooper()->profilerEnabled())
		{
			auto obj = Looper::CurrentLooper()->profiler();
			obj->tcpAcceptCount++;
		}
#endif

		//如果socket没有被关闭，则继续侦听
		if (ret == 0 && mSocket != INVALID_SOCKET)
		{
			//重用context
			context->mSock = INVALID_SOCKET;
			int ret = PostAccept(context);
			if (ret == 0)
			{
				postAgain = true;
			}
		}
		else
		{
			closesocket(context->mSock);
			context->mSock = INVALID_SOCKET;
		}

		if (postAgain)
		{
			//context保留着对TcpServer_Windows的一个引用
			//do nothing here
		}
		else
		{
			delete context;
			context = NULL;
		}

		break;
	}

	return 0;
}

int TcpServer_Windows::OnAccept(SOCKET s)
{
	//closesocket(s); return 0;

	int ret = -1;

	//有可能mSock已经被关闭//
	ret = setsockopt(s, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT, (char *)&mSocket, sizeof(mSocket));
	if (ret)
	{
		return -1;
	}

	//DV("%s,peer=%s",__func__,SockTool::GetPeerIP(s).c_str());

	{
		auto client(CreateChannel());
		if (client)
		{
			AddChild(client);
			ret = client->OnConnect((long)s,nullptr);
			if (ret)
			{
				client->Destroy();
			}
		}
		else
		{
			SockTool::CLOSE_SOCKET(s);
		}
	}

	return ret;
}

shared_ptr<Channel> TcpServer_Windows::CreateChannel()
{
	auto client(make_shared<TcpClient>());
	return client;
}

void TcpServer_Windows::Stop()
{
	if (mSocket != INVALID_SOCKET)
	{
		shutdown(mSocket, SD_BOTH);
		closesocket(mSocket);
		mSocket = INVALID_SOCKET;
	}
}

LRESULT TcpServer_Windows::OnMessage(UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg)
	{
	case BM_DESTROY:
	{
		Stop();
		break;
	}
	}

	return __super::OnMessage(msg, wp, lp);
}

#ifdef _CONFIG_OPENSSL
/*
中间证书检测地址：https://www.myssl.cn/tools/check-server-cert.html
通过此链接可以检测是否缺失中间证书；

https://www.myssl.cn/tools/check-server-cert.html
证书来源：	缺失证书
状态：	错误： 服务器缺少中间证书
*/

int TcpServer_Windows::InitSSL(const string& filePath)
{
	/*
	XiongWanPing(qoder) 2026.12.19
	原来logger初始化和证书加载混在一起，InitSSL被当成启动入口用。
	热更新证书时不能再走它：Logger::Instance().add每次都会再挂一个ConsoleChannel，
	setWriter每次重建AsyncLogWriter，reload几次日志就叠几层。
	所以把一次性动作和证书动作分开，证书部分交给ReloadSSL。
	*/
	static bool s_loggerInited = false;
	if (!s_loggerInited)
	{
		s_loggerInited = true;
		Logger::Instance().add(std::make_shared<ConsoleChannel>());
		//Logger::Instance().add(std::make_shared<FileChannel>("FileChannel", ShellTool::GetAppPath() + "/log/"));
		Logger::Instance().setWriter(std::make_shared<AsyncLogWriter>());
	}

	return ReloadSSL(filePath);
}

int TcpServer_Windows::ReloadSSL(const string& filePath)
{
	//热更新只做证书替换，不动logger等进程级初始化
	//加载证书，证书包含公钥和私钥
	auto ok = SSL_Initor::Instance().loadCertificate(filePath.data());
	//信任某个自签名证书
	ok &= SSL_Initor::Instance().trustCertificate(filePath.data());
	//不忽略无效证书证书(例如自签名或过期证书)
	SSL_Initor::Instance().ignoreInvalidCertificate(false);
	return ok ? 0 : -1;
}

/*
XiongWanPing(qoder) 2026.12.19
只读解析pem或p12里的站点证书，拿CN和生效/到期时间，不改动SSL_Initor的任何状态。
证书3个月一换，到期提醒、换证确认、挑最新一份证书都要用到这几个值。
[iot.ini的ssl.jjyChina/ssl.xinyi用的就是p12，所以两种格式都得认]
*/
int TcpServer_Windows::QuerySSLInfo(const string& filePath, string& cn, long long& notBeforeUnix, long long& notAfterUnix)
{
	cn.clear();
	notBeforeUnix = 0;
	notAfterUnix = 0;

	X509* cer = NULL;
	{
		BIO* bio = BIO_new_file(filePath.data(), "r");
		if (!bio)
		{
			return -1;
		}

		//pem里第一张证书就是站点证书，前面的私钥块会被自动跳过
		cer = PEM_read_bio_X509(bio, NULL, NULL, NULL);
		if (!cer)
		{
			//DER格式的证书再试一次，顺序和SSLUtil::loadPublicKey保持一致
			BIO_reset(bio);
			cer = d2i_X509_bio(bio, NULL);
		}
		BIO_free(bio);
	}

	if (!cer)
	{
		/*
		按真正的PKCS12再试一次。后缀不作数：iot.ini里ssl.jjyChina/ssl.xinyi指向的.p12
		其实多数就是改名的pem，框架那边也是先PEM再DER再PKCS12地按内容嗅探。
		这里不能借道SSLUtil::loadPublicKey：它会把路径写进全局gP12FilePath，
		那个全局是给makeSSLContext加载中间证书链用的，只读查询不该碰它。
		*/
		BIO* bio = BIO_new_file(filePath.data(), "r");
		if (!bio)
		{
			return -1;
		}

		PKCS12* p12 = d2i_PKCS12_bio(bio, NULL);
		BIO_free(bio);
		if (!p12)
		{
			return -1;
		}

		EVP_PKEY* pkey = NULL;
		//和InitSSL加载p12时一致，平台上的p12都是无密码的
		PKCS12_parse(p12, "", &pkey, &cer, NULL);
		PKCS12_free(p12);
		if (pkey)
		{
			EVP_PKEY_free(pkey);
		}
		if (!cer)
		{
			return -1;
		}
	}

	int ret = 0;
	do
	{
		auto name = X509_get_subject_name(cer);
		auto idx = X509_NAME_get_index_by_NID(name, NID_commonName, -1);
		if (idx < 0)
		{
			ret = -1;
			break;
		}

		unsigned char* utf8 = NULL;
		auto len = ASN1_STRING_to_UTF8(&utf8, X509_NAME_ENTRY_get_data(X509_NAME_get_entry(name, idx)));
		if (len > 0 && utf8)
		{
			cn.assign((const char*)utf8, len);
			OPENSSL_free(utf8);
		}

		//证书里的时间按UTC存，用_mkgmtime换算成unix秒
		struct tm tmBefore;
		memset(&tmBefore, 0, sizeof(tmBefore));
		struct tm tmAfter;
		memset(&tmAfter, 0, sizeof(tmAfter));
		if (ASN1_TIME_to_tm(X509_get0_notBefore(cer), &tmBefore) != 1
			|| ASN1_TIME_to_tm(X509_getm_notAfter(cer), &tmAfter) != 1)
		{
			ret = -1;
			break;
		}
		notBeforeUnix = (long long)_mkgmtime(&tmBefore);
		notAfterUnix = (long long)_mkgmtime(&tmAfter);
	} while (0);

	X509_free(cer);
	return ret;
}
#endif




}
}
}