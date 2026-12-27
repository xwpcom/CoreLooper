#include "stdafx.h"
#include "libhttp.inl"
#include "libhttp/httpget.h"
#include "libhttp/httppost.h"
#include <fstream>//bench_throughput写结果文件用

static const char* TAG = "Http";

using namespace Bear::Core;
using namespace Bear::Core::FileSystem;
using namespace Bear::Core::Net;
using namespace Bear::Core::Net::Http;

#ifdef _MSC_VER
#include "parser_unittest.h"
#include "libhttp/httpacker.h"
#include "string/stringparam.h"
#include "libhttp/telnet.h"

#include "CppUnitTest.h"
#define new DEBUG_NEW
using namespace Microsoft::VisualStudio::CppUnitTestFramework;

using namespace Bear::Telnet;

using namespace mediakit;

namespace mediakit {

string FindField(const char* buf, const char* start, const char* end, int bufSize) {
	if (bufSize <= 0) {
		bufSize = strlen(buf);
	}
	const char* msg_start = buf, * msg_end = buf + bufSize;
	int len = 0;
	if (start != NULL) {
		len = strlen(start);
		msg_start = strstr(buf, start);
	}
	if (msg_start == NULL) {
		return "";
	}
	msg_start += len;
	if (end != NULL) {
		msg_end = strstr(msg_start, end);
		if (msg_end == NULL) {
			return "";
		}
	}
	return string(msg_start, msg_end);
}

}//namespace mediakit
vector<string> split(const string& s, const char* delim) {
	vector<string> ret;
	int last = 0;
	int index = s.find(delim, last);
	while (index != string::npos) {
		if (index - last > 0) {
			ret.push_back(s.substr(last, index - last));
		}
		last = index + strlen(delim);
		index = s.find(delim, last);
	}
	if (s.size() - last > 0) {
		ret.push_back(s.substr(last));
	}
	return ret;
}

namespace HttpUnitTest
{

class Ajax_Info :public AjaxHandler
{
	DECLARE_AJAX_CLASS(Ajax_Info)
protected:
	string Process(const NameValue& params)
	{

		XmlString x;
		x.AddItem("Name", "Bear");
		x.AddItem("Age", "37");

		auto ack = StringTool::Format(
			"<Result><Error>0</Error>%s</Result>"
			,x.GetString().c_str()
		);
		return ack;
	}
};

IMPLEMENT_AJAX_CLASS(Ajax_Info, "Info", "")

TEST_CLASS(Http)
{
public:
	TEST_METHOD(ParseHeader)
	{
		Parser obj;
		obj.Parse(
			"GET /index.html HTTP/1.1\r\n"
			"Name: bear\r\n"
			"name: xwp\r\n"
			"\r\n"
		);

		DV("Name=%s", obj["Name"].c_str());
		DV("name=%s", obj["name"].c_str());
		DV("player=%s", obj["player"].c_str());
		
		//map<string,string> //用map能实现大小写无关吗，有待测试
	}

	TEST_METHOD(ParseUrl_httpTool)
	{
		{
			string url = "http://122.224.145.113:18220/sz-access/dataAccess/fireWaterTank?removeUrlHeader=1&headers=X-Apig-AppCode=ce3b32701cd84f0eb67ae4aca17b25e9cf83f41171f6447fac7868118d10a21f";
			string uri;
			NameValue params;

			string host;
			int port;
			string pageUrl;
			bool useHttps = false;
			HttpTool::ParseUrl(url,host, port, pageUrl,&useHttps);
			HttpTool::ParseUrlParam(pageUrl, uri, params);
			int x = 0;

		}

		string url = "/tree.xml?url=DemoHandler";
		string uri;
		NameValue params;
		HttpTool::ParseUrlParam(url, uri, params);
		Assert::AreEqual(params.GetString("url").c_str(),"DemoHandler");
		params.Dump();
	}

	TEST_METHOD(http_parseUrl)
	{
		//临时截断字符串,并在析构时自动恢复
		class AutoZero
		{
		public:
			AutoZero(char* ps)
			{
				mChar = *ps;
				mPtr = ps;
				*mPtr = 0;
			}
			AutoZero(uint8_t* ps)
			{
				mChar = *ps;
				mPtr = (char*)ps;
				*mPtr = 0;
			}
			~AutoZero()
			{
				*mPtr = mChar;
			}
		private:
			char* mPtr = nullptr;
			char mChar = 0;
		};


		char request[] = {"GET /hello HTTP/1.1\r\n\r\n"};

		char szReq[128] = {};
		char szUrl[4 * 1024] = {};//url可以用?加参数,所以可能比较长
		char szHttpVer[16] = {};

		auto lineEnd = strstr(request, "\r\n");
		if (lineEnd)
		{
			auto space = strchr(request, ' ');
			const char* urlBegin = nullptr;
			if (space)
			{
				strncpy(szReq, request, space-request);
				urlBegin = space + 1;
			}

			AutoZero zero(lineEnd);

			if (urlBegin)
			{
				auto verBegin = strrchr(urlBegin, ' ');
				if (verBegin)
				{
					auto ver = string(verBegin, lineEnd - verBegin);
					auto urlEnd = verBegin;
					if (urlBegin && urlEnd > urlBegin)
					{
						auto url = string(urlBegin, urlEnd - urlBegin);
 						strncpy(szUrl, url.c_str(), sizeof(szUrl) - 1);
					}
				}
			}
		}

		int x = 0;
	}

	TEST_METHOD(Http_Https_Server_Demo)
	{
		class MainLooper :public MainLooperBase
		{
			void OnCreate()
			{
				__super::OnCreate();

				string webRootFolder = "g:/test/web/";
				auto config = make_shared<tagWebServerConfig>();
				auto ajaxHandler = make_shared<AjaxCommandHandler>();
				AddChild(ajaxHandler);

				{
					auto jsonHandler = make_shared<JsonHandler>();
					AddChild(jsonHandler);
					config->mJsonHandler = jsonHandler;
				}


				config->mWebRootFolder = webRootFolder.c_str();
				config->mAjaxCommandHandler = ajaxHandler;

				{
					auto svr(make_shared<HttpServer>());
					svr->SetConfig(config);

					AddChild(svr);
					int ret = svr->StartServer(80);
				}

				{
					auto crtFile = "D:/bear/server/bin/bear.jjyip.com.p12";
					//auto crtFile = "D:/bear/server/bin/xwpcom.tpddns.cn.p12";//这个没备案，不能在微信小程序中使用
					TcpServer_Windows::InitSSL(crtFile);

					for(int i=0;i<2;i++)
					{
						auto svr(make_shared<HttpServer>());
						svr->SetConfig(config);

						svr->EnableTls();

						AddChild(svr);

						int port = i == 0 ? 443 : 8443;
						int ret = svr->StartServer(port);
					}
					
					{
						auto svr(make_shared<HttpServer>());
						svr->SetConfig(config);

						//svr->EnableTls();

						AddChild(svr);

						int port = 80;
						int ret = svr->StartServer(port);
					}

				}

				//postDelayedRunnable(make_shared<DelayExitRunnable>(), 60 * 1000);
			}
		};

		make_shared<MainLooper>()->StartRun();
	}
	
	TEST_METHOD(Http_simple_web_server)
	{
		class MainLooper :public MainLooperBase
		{
			void OnCreate()
			{
				__super::OnCreate();

				auto config = make_shared<tagWebServerConfig>();
				config->mWebRootFolder = "d:/test/webRoot/";
				auto svr(make_shared<HttpServer>());
				svr->SetConfig(config);

				AddChild(svr);
				svr->StartServer(80);
			}
		};

		make_shared<MainLooper>()->StartRun();
	}

	TEST_METHOD(Tree)
	{
		class MainLooper :public MainLooperBase
		{
			void OnCreate()
			{
				__super::OnCreate();

				auto svr(make_shared<HttpServer>());
				AddChild(svr);

				{
					string webRootFolder = "g:/test/web/";
					auto config = make_shared<tagWebServerConfig>();
					auto ajaxHandler = make_shared<AjaxCommandHandler>();
					config->mWebRootFolder = webRootFolder.c_str();
					config->mAjaxCommandHandler = ajaxHandler;
					svr->SetConfig(config);
					svr->AddChild(ajaxHandler);
				}

				int ret = svr->StartServer(80);

				postDelayedRunnable(make_shared<DelayExitRunnable>(), 30 * 1000);

				{
					class DemoHandler :public Handler
					{
						SUPER(Handler);

						void OnCreate()
						{
							__super::OnCreate();

							SetObjectName("DemoHandler");
							SetTimer(mTimerTest, 1000);

							BindProcData(mData, "mData");
							BindProcData(mString, "mString");
						}

						void OnTimer(long id)
						{
							if (id == mTimerTest)
							{
								mData++;

								auto now = ShellTool::GetCurrentTimeMs();
								mString = StringTool::Format("%02d:%02d:%02d",now.hour,now.minute,now.second);
								return;
							}

							__super::OnTimer(id);
						}

					protected:
						int mData=0;
						string mString;
						long mTimerTest=0;
					};

					AddChild(make_shared<DemoHandler>());
				}
			}
		};

		make_shared<MainLooper>()->StartRun();
	}
	
	TEST_METHOD(HttpDownload)
	{
		//测试http下载速度,可用来测试设备和电脑之间的网络连接速度，稳定性等指标
		class MainLooper :public MainLooperBase
		{
			void OnCreate()
			{
				__super::OnCreate();

				auto obj(make_shared<HttpGet>());
				AddChild(obj);

				obj->SignalHttpGetAck.connect(this,&MainLooper::OnHttpAck);

				string url = "http://192.168.1.9:8080/cool2.1.rar";
				url = "http://download.agora.io/sdk/release/Agora_Native_SDK_for_Windows_v2_2_1_FULL.zip";
				//url = "http://www.nsfocus.com.cn/";
				string saveAsFilePath = "d:/x.rar";
				obj->Execute(url, saveAsFilePath);
			}

			void OnHttpAck(Handler* handler, string&, int error, ByteBuffer&)
			{
				auto obj = dynamic_cast<HttpGet*>(handler);
				if (error == 0)
				{
					DW("download success,speed=%.1f KB/S", obj->GetSpeed());
				}
				else
				{
					DW("download fail,error=%d", error);
				}

				PostQuitMessage();
			}
		};

		make_shared<MainLooper>()->StartRun();
	}

	TEST_METHOD(HttpsGet2)
	{
		class MainLooper :public MainLooperBase
		{
			void OnCreate()
			{
				__super::OnCreate();

				auto obj = make_shared<HttpGet>();
				AddChild(obj);
				obj->EnableTls();

				auto url = "https://gateway.shuiwutong.com.cn/flhiot/api/datacollect/http/haitian";
				obj->SignalHttpGetAck.connect(this, &MainLooper::OnHttpGetAck);
				obj->Execute(url);

			}

			void OnHttpGetAck(Handler* handler, string& url, int error, ByteBuffer& box)
			{
				auto obj = dynamic_cast<HttpGet*>(handler);

				box.MakeSureEndWithNull();
				LogV(TAG, "%s",box.data());
				int x = 0;
			}

		};

		make_shared<MainLooper>()->StartRun();

	}
	TEST_METHOD(HttpsGet)
	{
		class MainLooper :public MainLooperBase
		{
			void OnCreate()
			{
				__super::OnCreate();

				auto obj = make_shared<HttpGet>();
				AddChild(obj);
				string url = "https://163.com/index.htm";
				if (url.find("https") != -1)
				{
					obj->EnableTls();
				}
				obj->SignalHttpGetAck.connect(this, &MainLooper::OnHttpGetAck);
				obj->Execute(url);

				{
					postDelayedRunnable(make_shared<DelayExitRunnable>(), 5 * 1000);
				}
			}

			void OnHttpGetAck(Handler*, string& url, int error, ByteBuffer& box)
			{
				int x = 0;
			}

		};

		make_shared<MainLooper>()->StartRun();

	}
	
	TEST_METHOD(HttpGet_)
	{
		class MainLooper :public MainLooperBase
		{
			string mTag = "httpGet";
			void OnCreate()
			{
				__super::OnCreate();

				auto obj = make_shared<HttpGet>();
				AddChild(obj);
				//obj->SetHttpAction("POST");

				auto url = "http://cs.xqxyd.com/dimai.php";
				url = "192.168.1.3/index.htm";
				obj->Execute(url, [this](const string& url, int error, ByteBuffer& box) {
					const char* data = (char*)box.data();
					LogV(mTag, "testHttp.ack=%s", data);
							 });
				postDelayedRunnable(make_shared<DelayExitRunnable>(), 5 * 1000);
			}

			void OnHttpGetAck(Handler*, string& url, int error, ByteBuffer& box)
			{
				int x = 0;
			}

		};

		make_shared<MainLooper>()->StartRun();

	}

	TEST_METHOD(websocket)
	{
		//http://www.blue-zero.com/WebSocket/
		//注意要在路由器做端口映射，然后采用wan ip,不能使用lan/local ip
		//ws://219.133.68.41:8080
		class MainLooper :public MainLooperBase
		{
			void OnCreate()
			{
				__super::OnCreate();

				auto svr(make_shared<HttpServer>());
				AddChild(svr);

				{
					string webRootFolder = "g:/test/web/";
					auto config = make_shared<tagWebServerConfig>();
					auto ajaxHandler = make_shared<AjaxCommandHandler>();
					config->mWebRootFolder = webRootFolder.c_str();
					config->mAjaxCommandHandler = ajaxHandler;
					svr->SetConfig(config);
					svr->AddChild(ajaxHandler);
				}

				int ret = svr->StartServer(8080);

				postDelayedRunnable(make_shared<DelayExitRunnable>(), 30 * 1000);
			}
		};

		make_shared<MainLooper>()->StartRun();
	}

	TEST_METHOD(HttpAcker_)
	{
		{
			HttpAcker obj;
			obj.Parse(
				"HTTP/1.1 200 OK\r\n"
				"\r\n"
			);

			Assert::IsTrue(obj.version() == "HTTP/1.1");
			Assert::IsTrue(obj.code() == 200);
		}
		{
			HttpAcker obj;
			obj.Parse(
				"HTTP/1.1 200 OK\r\n"
				"Server: webserver\r\n"
				"Content-Type: application/xml\r\n"
				"Set-Cookie: WebSession_0eb6f4251b=2a65bbbaeb553b3a01a5e93c783d8fd2c67406a333eb6ffc83269ddd60843b98; path=/;HttpOnly\r\n"
				"\r\n"
			);

			Assert::IsTrue(obj.version() == "HTTP/1.1");
			Assert::IsTrue(obj.code() == 200);

			auto& fields = obj.fields();
			Assert::IsTrue(fields["Server"] == "webserver");
			Assert::IsTrue(fields["Content-Type"] == "application/xml");

			auto setCookie = fields["Set-Cookie"];
			LogV(TAG, "Set-Cookie=[%s]", setCookie.c_str());
			Assert::IsTrue(setCookie == "WebSession_0eb6f4251b=2a65bbbaeb553b3a01a5e93c783d8fd2c67406a333eb6ffc83269ddd60843b98; path=/;HttpOnly");

			{
				auto& items = StringParam::ParseItems(setCookie, "; ");
				for (auto& item : items)
				{
					LogV(TAG, "[%s]=[%s]", item.first.c_str(), item.second.c_str());
				}

				auto key = items["WebSession_0eb6f4251b"];
				Assert::IsTrue(key == "2a65bbbaeb553b3a01a5e93c783d8fd2c67406a333eb6ffc83269ddd60843b98");
			}
		}

		{
			HttpAcker obj;
			obj.Parse(
				"HTTP/1.1 200 OK\r\n"
				"Content-Length: 5\r\n"
				"\r\n"
				"Hello"
				"extraData"//故意增加其他数据
			);

			auto& body = obj.body();
			Assert::IsTrue(body == "Hello");
		}

		{
			HttpAcker obj;
			obj.Parse(
				"HTTP/1.1 200 OK\r\n"
				"Transfer-Encoding: chunked\r\n"
				"\r\n"
				"74\r\n"
				"{\"access_token\":\"910c6a99-64bd-4bae-84d6-0eba452e5390\",\"token_type\":\"bearer\",\"expires_in\":6819,\"scope\":\"connon-api\"}\r\n"
				"0\r\n"
			);

			auto& body = obj.body();
			auto sz = body.c_str();
			Assert::IsTrue(body == "{\"access_token\":\"910c6a99-64bd-4bae-84d6-0eba452e5390\",\"token_type\":\"bearer\",\"expires_in\":6819,\"scope\":\"connon-api\"}");
			Assert::IsTrue(body.length() == 0x74);
		}
		{
			HttpAcker obj;
			obj.Parse(
				"HTTP/1.1 200 OK\r\n"
				"Transfer-Encoding: chunked\r\n"
				"\r\n"
				"74\r\n"
				"{\"access_token\":\"910c6a99-64bd-4bae-84d6-0eba452e5390\",\"token_type\":\"bearer\",\"expires_in\":6819,\"scope\":\"connon-api\"}\r\n"
				"5\r\n"
				"Hello\r\n"
				"0\r\n"
			);

			auto& body = obj.body();
			auto sz = body.c_str();
			Assert::IsTrue(body == "{\"access_token\":\"910c6a99-64bd-4bae-84d6-0eba452e5390\",\"token_type\":\"bearer\",\"expires_in\":6819,\"scope\":\"connon-api\"}Hello");
			Assert::IsTrue(body.length() == 0x79);
		}
	}
	
	TEST_METHOD(StressTest)
	{
		/*
		2021.01.11
		最近发现iot经常crash在libhttp.dll,call stack耗尽，导致没法生成.dmp文件
		*/

		class MainLooper :public MainLooperBase
		{
			long mTimer_Test=0;
			void OnCreate()
			{
				__super::OnCreate();

				SetTimer(mTimer_Test, 100);
			}

			void OnTimer(long id)
			{
				if (id == mTimer_Test)
				{
					TestHttpPost();
					TestDownloadFile();
					return;
				}

				__super::OnTimer(id);
			}

			int TestHttpPost()
			{
				auto obj = make_shared<HttpPost>();
				AddChild(obj);
				obj->SetServerPort("192.168.1.3", 79);
				string url = StringTool::Format("/ISAPI/Security/sessionLogin?timeStamp=%lld", (LONGLONG)time(nullptr));
				obj->AddHeader("Content-Type", "application/x-www-form-urlencoded; charset=UTF-8");

				{
					string user = "bear";
					string sn = "123";

					string text = "<SessionLogin>";
					XmlString x;
					x.AddItem("userName", user);
					x.AddItem("password", sn);
					text += x.GetString().c_str();
					text += "</SessionLogin>";
					ByteBuffer box;
					box.Write(text);

					obj->SetBodyRawData(box);
				}

				class PostAckHandler :public HttpPostAckHandler
				{
				public:
					shared_ptr< Handler> mRef;
					sigslot::signal2<int, const string&> SignalLoginAck;
					sigslot::signal1<HttpPostAckHandler*> SignalFinish;
					PostAckHandler()
					{
						LogV(TAG, "%s(%p)", __func__, this);
					}
					~PostAckHandler()
					{
						LogV(TAG, "%s(%p)", __func__, this);
					}
				protected:
					void OnPostAck(const string& ack)
					{
						LogV(TAG, "%s", ack.c_str());
						SignalLoginAck(0, ack);
					}

					void OnPostFail(int error, string desc)
					{
						LogW(TAG, "%s,desc=[%s]", __func__, desc.c_str());
						Destroy();
						SignalLoginAck(-1, "");
					}

					void Destroy()
					{
						SignalFinish(this);
					}
				};

				auto handler = make_shared<PostAckHandler>();
				handler->SignalLoginAck.connect(this, &MainLooper::OnLoginAck);
				handler->mRef = shared_from_this();
				obj->SetAckHandler(handler);
				obj->Start(url);
				return 0;
			}

			void OnLoginAck(int error, const string& ack)
			{

			}

			/* 下载超大文件，注意不要保存在ssd */
			void TestDownloadFile()
			{
				static int idx = -1;
				if (idx >= 2)
				{
					return;
				}

				++idx;

				auto obj(make_shared<HttpGet>());
				AddChild(obj);

				obj->SignalHttpGetAck.connect(this, &MainLooper::OnDownloadAck);

				string url = "http://192.168.1.3:79/historyDownload/office2007.zip";
				//url = "http://download.agora.io/sdk/release/Agora_Native_SDK_for_Windows_v2_2_1_FULL.zip";
				//url = "http://www.nsfocus.com.cn/";
				string saveAsFilePath = StringTool::Format("e:/test/%04d.zip",idx);
				obj->Execute(url, saveAsFilePath);
			}
			void OnDownloadAck(Handler* handler, string&, int error, ByteBuffer&)
			{
				auto obj = dynamic_cast<HttpGet*>(handler);
				if (error == 0)
				{
					LogV(TAG, "download success,speed=%.1f KB/S", obj->GetSpeed());	/* 本机约50MB/s */
				}
				else
				{
					LogW(TAG,"download fail,error=%d", error);
				}

			}

		};

		make_shared<MainLooper>()->StartRun();
	}

	TEST_METHOD(uploadFile)
	{
		class MainLooper :public MainLooperBase
		{
			void OnCreate()
			{
				__super::OnCreate();

				//string fileName = "2013.10.02.zip";
				//string filePath = "F:/Picture&Video/" + fileName;

				string fileName = "xg.bin";
				string filePath = "d:/" + fileName;

				auto obj = make_shared<HttpPost>();
				AddChild(obj);

				auto t = ShellTool::GetCurrentTimeMs();
				auto time = StringTool::Format("%04d.%02d.%02d_%02d.%02d.%02d"
					, t.year
					, t.month
					, t.day
					, t.hour
					, t.minute
					, t.second
				);

				string noise;
				noise = StringTool::Format("%d", 123);
				string uid = "00000EMU";

				obj->SetServerPort(
					"iot.jjyip.com"
					, 80);
				obj->AddFile("logFile", filePath);

				class AckHandler :public HttpPostAckHandler
				{
					void OnPostAck(const string& ack)
					{
						LogV(TAG, "%s,ack=[%s]", __func__, ack.c_str());
						OnAck(0);
					}

					void OnPostFail(int error, string desc)
					{
						LogV(TAG, "%s,desc=[%s]", __func__, desc.c_str());
						OnAck(error);
					}

					void OnAck(int error)
					{
						LogV(TAG, error == 0 ? u8"上传文件成功" : u8"上传文件失败");

						GetMainLooper()->PostQuitMessage();
					}

				public:
					weak_ptr<Handler> mManager;
				};

				auto handler = make_shared<AckHandler>();
				handler->mManager = shared_from_this();
				obj->SetAckHandler(handler);

				obj->Start("/uploadFile?tag=mcuLog&uid=00000EMU&fileName=" + fileName);
				//obj->Start("/uploadFile?tag=mcuLog&uid=00000EMU");
			}
		};

		make_shared<MainLooper>()->StartRun();
	}

	TEST_METHOD(testHttpPost)
	{
		class MainLooper :public MainLooperBase
		{
			void OnCreate()
			{
				__super::OnCreate();

				reportData();
			}

			void reportData()
			{
				string url = "http://iot1.jjyip.com/reportData.json?hello";
				string uid = "00000EMU";

				DynamicJsonBuffer jBuf;
				auto& json = jBuf.createObject();
				json["uid"] = uid;
				json["cmd"] = "test";

				string text;

				auto obj = make_shared<HttpPost>();
				AddChild(obj);

				if (url.find("https") != string::npos)
				{
					obj->EnableTls();
				}

				obj->AddHeader("Content-Type", "application/json");
				obj->SetBody(text);

				string urlNew = url;
				//addLogText(uid, StringTool::Format("doHttpPost,url=[%s],body=[%s]", url.c_str(), text.c_str()));

				obj->Start(urlNew, [this, uid](const string& url, int error, const string& ack) {
					//addLogText(uid, StringTool::Format("url=[%s],ack=[%s],error=%d", url.c_str(), ack.c_str(), error));
					LogV(TAG, "error=%d,uid=%s,url=[%s],ack=[%s]", error, uid.c_str(), url.c_str(), ack.c_str());
				});
			}
		};

		make_shared<MainLooper>()->StartRun();
	}

	/*
	XiongWanPing(qoder) 2026.12.20
	libhttp吞吐基准,三段依次跑:
	1)串行上传:一张传完再传下一张,量单次请求耗时(含建连接)
	2)并发上传:恒定N路在途,量服务端聚合吞吐(模拟设备集中上报)
	3)串行下载:取web根目录下的静态文件,模拟小程序看图
	上传走生产路由/uploadFile?tag=cameraSnap,落到mMediaRootPath/uid/yyyy-mm-dd/
	结果写d:/test/httpbench/result.txt
	局限:客户端和服务端在同机回环,不经过网卡,只代表libhttp自身的处理上限
	*/
	TEST_METHOD(bench_throughput)
	{
		const string baseDir = "d:/test/httpbench";
		File::CreateFolderForFile((baseDir + "/www/x").c_str());
		File::CreateFolderForFile((baseDir + "/media/x").c_str());

		//服务端跑在独立looper,不和客户端抢同一条线程
		class BenchServer :public Looper
		{
			SUPER(Looper);
		public:
			string mWebRoot;
			string mMediaRoot;
			int    mPort = 0;

			void OnCreate()
			{
				__super::OnCreate();
				SetObjectName("BenchServer");

				auto config = make_shared<tagWebServerConfig>();
				config->mWebRootFolder = mWebRoot;
				config->mMediaRootPath = mMediaRoot;

				auto svr = make_shared<HttpServer>();
				svr->SetConfig(config);
				AddChild(svr);
				svr->StartServer(mPort);
			}
		};

		class Bench :public MainLooperBase
		{
			SUPER(MainLooperBase);
		public:
			string mTag = "httpBench";
			string mDir;
			string mUploadFile;
			shared_ptr<BenchServer> mSrv;
			int    mPort = 18080;
			long   mUploadBytes = 200 * 1024;
			long   mDownloadBytes = 2 * 1024 * 1024;
			int    mSeqTotal = 20;
			int    mConcTotal = 60;
			int    mConc = 20;

			int    mSeq = 0;
			int    mSent = 0;
			int    mRecv = 0;
			int    mInflight = 0;
			int    mFail = 0;
			ULONGLONG mTick = 0;
			ULONGLONG mLatencySum = 0;
			ULONGLONG mLatencyMax = 0;
			string  mReport;

			void OnCreate()
			{
				__super::OnCreate();

				WriteBytes(mDir + "/src.jpg", mUploadBytes);
				WriteBytes(mDir + "/www/bench.bin", mDownloadBytes);
				mUploadFile = mDir + "/src.jpg";

				mSrv = make_shared<BenchServer>();
				mSrv->mWebRoot = mDir + "/www/";
				mSrv->mMediaRoot = mDir + "/media/";
				mSrv->mPort = mPort;
				AddChild(mSrv);
				mSrv->Start();

				Append(StringTool::Format("libhttp吞吐基准 端口=%d 上传=%ldKB/张 下载=%ldKB/次 串行%d次 并发%d路x%d次\n"
					, mPort, mUploadBytes / 1024, mDownloadBytes / 1024, mSeqTotal, mConc, mConcTotal));

				//等服务端监听就绪
				post([this]() {
					mSeq = 0;
					mTick = ShellTool::GetTickCount64();
					StepSeqUpload();
				}, 1000);

				//兜底:任何一段卡住也要落盘退出,别把测试宿主挂死
				post([this]() {
					Append("timeout,benchmark unfinished\n");
					ofstream ofs(mDir + "/result.txt");
					ofs << mReport;
					ofs.close();
					Quit();
				}, 60 * 1000);
			}

			//收尾要停掉服务端线程,否则进程不退出,vstest会一直挂着
			void Quit()
			{
				mSrv->PostQuitMessage();
				mSrv = nullptr;
				PostQuitMessage();
			}

			//发起一次multipart上传,完成后回调error
			void NewPost(int seq, std::function<void(int)> done)
			{
				auto obj = make_shared<HttpPost>();
				AddChild(obj);
				obj->SetServerPort("127.0.0.1", mPort);
				obj->AddFile("file", mUploadFile);

				auto t = tagTimeMs::now();
				//cameraSnap要求date长度>=8,否则CreateField返回nullptr
				auto url = StringTool::Format("/uploadFile?tag=cameraSnap&uid=BENCH&date=%04d%02d%02d&fileName=bench_%04d.jpg"
					, t.year, t.month, t.day, seq);

				obj->Start(url, [done](const string&, int error, const string&) {
					done(error);
				});
			}

			void StepSeqUpload()
			{
				if (mSeq >= mSeqTotal)
				{
					auto ms = ShellTool::GetTickCount64() - mTick;
					Append(StringTool::Format("串行上传:%d张 失败%d 总用时%llu ms 平均%.1f ms/张 最大%llu ms 吞吐%.2f Mbps\n"
						, mSeqTotal, mFail, ms
						, mSeqTotal ? (double)mLatencySum / mSeqTotal : 0.0
						, mLatencyMax
						, Mbps((double)mUploadBytes * mSeqTotal, ms)));

					mSent = 0;
					mFail = 0;
					mRecv = 0;
					mInflight = 0;
					mTick = ShellTool::GetTickCount64();
					FillWindow();
					return;
				}

				++mSeq;
				auto t0 = ShellTool::GetTickCount64();
				NewPost(mSeq, [this, t0](int error) {
					auto ms = ShellTool::GetTickCount64() - t0;
					if (error) ++mFail;
					mLatencySum += ms;
					mLatencyMax = MAX(mLatencyMax, ms);
					StepSeqUpload();
				});
			}

			//维持mConc路在途,直到发完mConcTotal次
			void FillWindow()
			{
				while (mSent < mConcTotal && mInflight < mConc)
				{
					++mSent;
					++mInflight;
					NewPost(mSent, [this](int error) {
						if (error) ++mFail;
						--mInflight;
						++mRecv;
						if (mRecv >= mConcTotal)
						{
							auto ms = ShellTool::GetTickCount64() - mTick;
							Append(StringTool::Format("并发上传:%d路x%d张 失败%d 总用时%llu ms %.1f 张/秒 吞吐%.2f Mbps\n"
								, mConc, mConcTotal, mFail, ms
								, ms ? mConcTotal * 1000.0 / ms : 0.0
								, Mbps((double)mUploadBytes * mConcTotal, ms)));

							mSeq = 0;
							mLatencySum = 0;
							mLatencyMax = 0;
							mTick = ShellTool::GetTickCount64();
							StepDownload();
							return;
						}
						FillWindow();
					});
				}
			}

			void StepDownload()
			{
				if (mSeq >= mSeqTotal)
				{
					auto ms = ShellTool::GetTickCount64() - mTick;
					Append(StringTool::Format("串行下载:%d次 总用时%llu ms 平均%.1f ms/次 最大%llu ms 吞吐%.2f Mbps\n"
						, mSeqTotal, ms
						, mSeqTotal ? (double)mLatencySum / mSeqTotal : 0.0
						, mLatencyMax
						, Mbps((double)mDownloadBytes * mSeqTotal, ms)));

					Append("done\n");
					ofstream ofs(mDir + "/result.txt");
					ofs << mReport;
					ofs.close();

					Quit();
					return;
				}

				++mSeq;
				auto t0 = ShellTool::GetTickCount64();
				auto obj = make_shared<HttpGet>();
				AddChild(obj);
				auto url = StringTool::Format("http://127.0.0.1:%d/bench.bin", mPort);
				obj->Execute(url, mDir + "/dl.tmp", [this, t0](const string&, int error, ByteBuffer&) {
					auto ms = ShellTool::GetTickCount64() - t0;
					if (error) ++mFail;
					mLatencySum += ms;
					mLatencyMax = MAX(mLatencyMax, ms);
					StepDownload();
				});
			}

			static void WriteBytes(const string& path, long bytes)
			{
				FILE* f = fopen(path.c_str(), "wb");
				if (!f)
				{
					return;
				}
				char buf[8192];
				for (auto i = 0; i < (int)sizeof(buf); i++)
				{
					buf[i] = (char)(i * 7 + 13);
				}
				while (bytes > 0)
				{
					auto n = bytes > (long)sizeof(buf) ? (long)sizeof(buf) : bytes;
					fwrite(buf, 1, (size_t)n, f);
					bytes -= n;
				}
				fclose(f);
			}

			static double Mbps(double bytes, ULONGLONG ms)
			{
				if (ms == 0)
				{
					ms = 1;
				}
				return bytes * 8.0 / 1000000.0 / (ms / 1000.0);
			}

			void Append(const string& s)
			{
				LogW(mTag, "%s", s.c_str());
				mReport += s;
			}
		};

		auto obj = make_shared<Bench>();
		obj->mDir = baseDir;
		obj->StartRun();
	}

	/*
	XiongWanPing(qoder) 2026.12.20
	落盘命名的两个纯函数:uid白名单、文件名按段清洗
	*/
	TEST_METHOD(upload_name_helpers)
	{
		//uid要当目录名用,只能字母数字下划线连字符
		Assert::IsTrue(HttpTool::IsSafeName("STL04427MEE"));
		Assert::IsTrue(HttpTool::IsSafeName("a_b-c_1"));
		Assert::IsFalse(HttpTool::IsSafeName(""));
		Assert::IsFalse(HttpTool::IsSafeName("../x"));
		Assert::IsFalse(HttpTool::IsSafeName("a/b"));
		Assert::IsFalse(HttpTool::IsSafeName("a\\b"));
		Assert::IsFalse(HttpTool::IsSafeName("a b"));
		Assert::IsFalse(HttpTool::IsSafeName("a.exe"));
		Assert::IsFalse(HttpTool::IsSafeName("uid=1"));
		Assert::IsFalse(HttpTool::IsSafeName(string(33, 'a')));
		Assert::IsTrue(HttpTool::IsSafeName(string(32, 'a')));

		//对端可控的文件名/字段名:空段、"."、".."、隐藏段一律丢掉,正常子目录保留
		Assert::AreEqual(string("evil.jpg"), HttpTool::SafeRelPath("../../../../evil.jpg"));
		Assert::AreEqual(string("b.jpg"), HttpTool::SafeRelPath("..\\..\\b.jpg"));
		Assert::AreEqual(string("a/b.jpg"), HttpTool::SafeRelPath("a/./b.jpg"));
		Assert::AreEqual(string("x/2026-12-20/y.jpg"), HttpTool::SafeRelPath("/x/2026-12-20/y.jpg"));
		Assert::AreEqual(string("2021-12-20 144203.jpg"), HttpTool::SafeRelPath("2021-12-20 144203.jpg"));
		Assert::AreEqual(string("media/a.jpg"), HttpTool::SafeRelPath("media/.git/../a.jpg"));
		Assert::AreEqual(string("a"), HttpTool::SafeRelPath("..\\..\\a"));
		Assert::AreEqual(string(""), HttpTool::SafeRelPath(""));
		Assert::AreEqual(string(""), HttpTool::SafeRelPath("../.."));
		Assert::AreEqual(string(""), HttpTool::SafeRelPath("..."));
		Assert::AreEqual(string(""), HttpTool::SafeRelPath("////"));
		//控制字符和变形分隔符不能在段内漏过去
		Assert::AreEqual(string("ab.jpg"), HttpTool::SafeRelPath("a\x01""b.jpg"));
		Assert::AreEqual(string("x"), HttpTool::SafeRelPath("\r\nx"));
		Assert::AreEqual(string("a/b"), HttpTool::SafeRelPath("a\\b"));
		//分隔符只当目录边界,段里的"..$"被丢掉后不会向上跳
		Assert::AreEqual(string("a/b"), HttpTool::SafeRelPath("a/../../b"));
		//超长截断,别拿它去撑爆后面的缓冲区
		Assert::AreEqual((size_t)128, HttpTool::SafeRelPath(string(200, 'a')).length());
	}

	/*
	XiongWanPing(qoder) 2026.12.20
	/uploadFile落盘路径的安全用例,三步依次跑:
	1)tag=jcamSnap:目录和文件名都由服务端生成,设备传的fileName要无效
	2)tag=cameraSnap:url参数fileName带"../../../../evil.jpg",要削成basename并留在本目录内
	3)uid带"../":CreateField要直接拒,回bad param,media外面不落任何东西
	现场(每条落盘路径、应答)写d:/test/httpguard/result.txt,失败时不用重跑
	*/
	TEST_METHOD(upload_path_guard)
	{
		const string baseDir = "d:/test/httpguard";
		File::CreateFolderForFile((baseDir + "/www/x").c_str());

		class GuardServer :public Looper
		{
			SUPER(Looper);
		public:
			string mWebRoot;
			string mMediaRoot;
			int    mPort = 0;

			void OnCreate()
			{
				__super::OnCreate();
				SetObjectName("GuardServer");

				auto config = make_shared<tagWebServerConfig>();
				config->mWebRootFolder = mWebRoot;
				config->mMediaRootPath = mMediaRoot;

				auto svr = make_shared<HttpServer>();
				svr->SetConfig(config);
				AddChild(svr);
				svr->StartServer(mPort);
			}
		};

		class Guard :public MainLooperBase
		{
			SUPER(MainLooperBase);
		public:
			string mTag = "httpGuard";
			string mDir;
			shared_ptr<GuardServer> mSrv;
			int    mPort = 18082;
			long   mUploadBytes = 200 * 1024;
			string mReport;
			string mBadUidAck;
			bool   mAllPass = true;
			bool   mChecked = false;
			bool   mFinished = false;

			void OnCreate()
			{
				__super::OnCreate();

				//上一轮的落盘要清干净,否则FileExists会被旧文件骗到
				File::DeleteFolder((mDir + "/media").c_str(), true);
				File::CreateFolderForFile(mDir + "/media/x");
				WriteBytes(mDir + "/src.jpg", mUploadBytes);

				//本轮结果从零开始写,Append之后都是追加
				ofstream ofs(mDir + "/result.txt");
				ofs.close();

				mSrv = make_shared<GuardServer>();
				mSrv->mWebRoot = mDir + "/www/";
				mSrv->mMediaRoot = mDir + "/media/";
				mSrv->mPort = mPort;
				AddChild(mSrv);
				mSrv->Start();

				post([this]() {
					Upload("/uploadFile?tag=jcamSnap&uid=GUARD001&fileName=../../../../evil.jpg"
						, [this](int error, const string& ack) {
							Append(StringTool::Format("case1 error=%d ack=[%s]\n", error, ack.c_str()));
							TraversalCase();
						});
				}, 1000);

				post([this]() {
					Append("timeout,guard cases unfinished\n");
					Finish();
				}, 60 * 1000);
			}

			void TraversalCase()
			{
				Upload("/uploadFile?tag=cameraSnap&uid=GUARD001&date=20261220&fileName=../../../../evil.jpg"
					, [this](int error, const string& ack) {
						Append(StringTool::Format("case2 error=%d ack=[%s]\n", error, ack.c_str()));
						BadUidCase();
					});
			}

			void BadUidCase()
			{
				Upload("/uploadFile?tag=cameraSnap&uid=../../escape&date=20261220&fileName=x.jpg"
					, [this](int error, const string& ack) {
						mBadUidAck = ack;
						Append(StringTool::Format("case3 error=%d ack=[%s]\n", error, ack.c_str()));
						Check();
					});
			}

			void Upload(const string& url, std::function<void(int, const string&)> done)
			{
				auto obj = make_shared<HttpPost>();
				AddChild(obj);
				obj->SetServerPort("127.0.0.1", mPort);
				obj->AddFile("file", mDir + "/src.jpg");
				obj->Start(url, [done](const string&, int error, const string& ack) {
					done(error, ack);
				});
			}

			void Check()
			{
				mChecked = true;
				auto t = tagTimeMs::now();
				//2026.12.27 落盘结构改为与生态流量cameraSnap同款:media/uid/yyyy-mm-dd/yyyy-mm-dd hhMMss.jpg
				auto dateFolder = StringTool::Format("%04d-%02d-%02d", t.year, t.month, t.day);
				auto snapFolder = StringTool::Format("%s/media/GUARD001/%s", mDir.c_str(), dateFolder.c_str());
				string snapName;
				auto n = CountFiles(snapFolder, snapName);
				Append(StringTool::Format("case1 snapFolder=[%s] files=%d name=[%s] len=%zd\n", snapFolder.c_str(), n, snapName.c_str(), File::Length(snapFolder + "/" + snapName)));
				//目录和文件名由服务端生成,设备传的fileName要无效
				Expect(n == 1, "jcamSnap在media/uid/yyyy-mm-dd下落1张图");
				Expect(File::Length(snapFolder + "/" + snapName) == (size_t)mUploadBytes, "jcam落盘大小和上传一致");
				Expect(snapName != "evil.jpg" && snapName.find("..") == string::npos, "jcam文件名由服务端生成,不采信设备");
				//文件名形如"yyyy-mm-dd hhMMss.jpg",与cameraSnap样本一致
				Expect(snapName.substr(0, 11) == dateFolder + " ", "jcam文件名以日期开头且日期与目录一致");
				//yyyy-mm-dd hhMMss.jpg = 10+1+6+4
				Expect(snapName.length() == 21, "jcam文件名形如yyyy-mm-dd hhMMss.jpg");
				//旧的media/jcam日期树不该再出现
				Expect(!File::PathIsDirectory(mDir + "/media/jcam"), "jcamSnap不再写media/jcam日期树");

				auto snapFile = StringTool::Format("%s/media/GUARD001/2026-12-20/evil.jpg", mDir.c_str());
				Append(StringTool::Format("case2 snapFile=[%s] exists=%d\n", snapFile.c_str(), File::FileExists(snapFile) ? 1 : 0));
				//穿越的fileName要削成basename,并且留在自己的日期目录里
				Expect(File::FileExists(snapFile), "穿越的fileName削成basename后落在原目录内");
				Expect(!File::FileExists(mDir + "/media/evil.jpg"), "不能写到media根");
				Expect(!File::FileExists("d:/evil.jpg"), "不能写到media之外");

				//非法uid:回错误应答,media内外都不落东西
				Expect(mBadUidAck.find("bad param") != string::npos, "非法uid回bad param应答");
				Expect(!File::PathIsDirectory(mDir + "/media/escape"), "非法uid不能在media下建目录");
				Expect(!File::PathIsDirectory("d:/escape"), "非法uid不能穿越出media");

				Append("done\n");
				Finish();
			}

			//断言不能在looper线程里做,失败会直接把测试宿主进程打崩;
			//这里只记结果,真正的Assert放回TEST_METHOD收尾
			void Expect(bool ok, const char* what)
			{
				if (!ok)
				{
					mAllPass = false;
				}
				Append(StringTool::Format("  %s %s\n", ok ? "PASS" : "FAIL", what));
			}

			void Finish()
			{
				if (mFinished)
				{
					return;
				}
				mFinished = true;

				if (!mChecked)
				{
					mAllPass = false;
				}

				mSrv->PostQuitMessage();
				mSrv = nullptr;
				PostQuitMessage();
			}

			static int CountFiles(const string& folder, string& firstName)
			{
				FileFinder finder;
				int n = 0;
				//FindNextFile返回FALSE时当前项(最后一项)仍要处理,不能break
				BOOL ok = finder.FindFile(folder);
				while (ok)
				{
					ok = finder.FindNextFile();
					if (finder.IsDots() || finder.IsDirectory())
					{
						continue;
					}
					++n;
					if (1 == n)
					{
						firstName = finder.GetFileName();
					}
				}
				finder.Close();
				return n;
			}

			static void WriteBytes(const string& path, long bytes)
			{
				FILE* f = fopen(path.c_str(), "wb");
				if (!f)
				{
					return;
				}
				char buf[8192];
				for (auto i = 0; i < (int)sizeof(buf); i++)
				{
					buf[i] = (char)(i * 7 + 13);
				}
				while (bytes > 0)
				{
					auto n = bytes > (long)sizeof(buf) ? (long)sizeof(buf) : bytes;
					fwrite(buf, 1, (size_t)n, f);
					bytes -= n;
				}
				fclose(f);
			}

			void Append(const string& s)
			{
				LogW(mTag, "%s", s.c_str());
				mReport += s;

				//边跑边落盘,进程被崩掉也留得住现场
				ofstream ofs(mDir + "/result.txt", std::ios::app);
				ofs << s;
				ofs.close();
			}
		};

		auto obj = make_shared<Guard>();
		obj->mDir = baseDir;
		obj->StartRun();

		Assert::IsTrue(obj->mChecked, L"三条用例要跑完,不能超时");
		Assert::IsTrue(obj->mAllPass, L"落盘路径安全用例有失败项,详见d:/test/httpguard/result.txt");
	}
};


TEST_CLASS(Telnet_)
{
	TEST_METHOD(telnetConnect)
	{
		class MainLooper :public MainLooperBase
		{
			void OnCreate()
			{
				__super::OnCreate();

				/*
				auto obj = make_shared<TelnetClient>();
				AddChild(obj);

				Bundle bundle;
				bundle.Set("address", "192.160.1.101");
				bundle.Set("port", 23);
				obj->StartConnect(bundle);
				*/
			}
		};

		make_shared<MainLooper>()->StartRun();
	}
};

}
#else

using namespace Bear::Core;
int main()
{
	LogV(TAG, "%s",__func__);

	class MainLooper :public MainLooperBase
	{
		SUPER(MainLooperBase);
		int mCount = 1;
		int mAcked = 0;

		void OnCreate()
		{
			__super::OnCreate();

			if (0)
			{
				string url = "https://163.com/index.htm";//pclinux test ok
				url = "https://iot.jjyip.com/reportDataEx.json?hello";//test fail
				auto obj = make_shared<HttpPost>();
				obj->EnableVerbose();
				obj->EnableTls();
				AddChild(obj);
				string body = "{}";

				obj->AddHeader("Content-Type", "application/json");
				obj->SetBody(body);

				obj->Start(url, [this](const string& url, int error, const string& ack)
					{
						LogI(TAG, "%s", ack.c_str());
						PostQuitMessage();
					}
				);

			}
			else
			{
				for (int i = 0; i < mCount; i++)
				{
					auto obj = make_shared<HttpGet>();
					AddChild(obj);
					obj->EnableTls();
					obj->EnableVerbose();
					obj->SetHttpAction("POST");

					string body = "{}";

					obj->AddHeader("Content-Type", "application/json");
					obj->SetBody(body);

					//auto url = "https://163.com/index.htm";
					auto url = "https://iot.jjyip.com/index.htm";
					obj->SignalHttpGetAck.connect(this, &MainLooper::OnHttpGetAck);
					obj->Execute(url);
				}
			}

			DelayExit(120*1000);
		}

		void OnHttpGetAck(Handler*, string& url, int error, ByteBuffer& box)
		{
			LogV(TAG, "%s,error=%d,data=[%s]",__func__,error,box.data());

			++mAcked;
			LogV(TAG, "recv acked count=%d", mAcked);
			if (mAcked == mCount)
			{
				PostQuitMessage();
			}
		}

		};

	make_shared<MainLooper>()->StartRun();
	return 0;
}
#endif

