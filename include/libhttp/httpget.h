#pragma once

#include "net/simpleconnect.h"
namespace Bear {
namespace Core {
namespace Net {
namespace Http {


//XiongWanPing 2018.07.11
//支持简单的http get和chunked
class HTTP_EXPORT HttpGet :public SimpleConnect
{
	SUPER(SimpleConnect)
public:
	HttpGet();
	virtual ~HttpGet();
	void setTag(const string& tag)
	{
		mTag = tag;
	}

	//url可以为http url,比如网页或文件
	virtual int Execute(const string& url, const string& saveAsFilePath, std::function<void(const string& url,int error,ByteBuffer& box)> fn=nullptr);
	virtual int Execute(const string& url, std::function<void(const string& url, int error, ByteBuffer& box)> fn = nullptr);
	sigslot::signal4<Handler*, string&, int, ByteBuffer&>	SignalHttpGetAck;
	sigslot::signal2 < Handler*, const string&> SignalDownloadFileDone;

	unordered_map<string, string>  mAckHeaders;

	//HTTP状态码(200/302/401...)。回调里的error只反映连接和收发是否成功,
	//服务端返回错误页时error仍然是0,要看状态码只能取这里
	int GetAckCode()const
	{
		return mAckInfo.mHttpAckCode;
	}

	//原始应答头(状态行+各字段,含结尾空行),按服务端原样保留。
	//mAckHeaders是解析后的键值表,键名大小写跟服务端走,还有些服务端根本不按规范发;
	//要认品牌(如Server: Demo-Webs)或取Location时用它最稳
	string mAckHeadRaw;

	//XiongWanPing(qoder) 2026.12.19
	//开启"读到对端关闭"模式:应答既无Content-Length又非chunked时(映翰通这类HTTP/1.0设备),
	//不再拿首段TCP数据就当正文结束,而是一直收到连接断开才以error=0交付。
	//默认关闭,保持OTA下载/平台上报等老用法行为不变。
	//开启后请求会自动带上Connection: close(调用方已自行设置时不覆盖)。
	//只有对端真正关闭连接时才以error=0交付正文;超时视为对方已发完但不关会话,
	//已收到正文时同样按error=0交付(本模式无长度可比对),连响应头都没收到仍报error=-1
	void SetReadToClose(bool on)
	{
		mReadToClose = on;
	}
	
	void SetHttpAction(const string& action)
	{
		mHttpAction = action;
	}
	void AddHeader(const string& name, const string& value);
	void SetBodyRawData(const ByteBuffer& box);
	void SetBody(const string& body);

	//返回下载速度,单位:KB/S,仅在下载成功后有意义
	double GetSpeed()const
	{
		return mAckInfo.mSpeed;
	}
protected:
	void OnDestroy();

	void OnConnect(Channel *endPoint, long error, ByteBuffer *pBox, Bundle* extraInfo);
	//XiongWanPing(qoder) 2026.12.19 连接断开:处于"等对端关闭"状态时正文已收完,按成功交付
	void OnClose(Channel* endPoint)override;
	void ParseInbox();
	void OnRecvHttpAckBody(LPVOID data, int dataLen);

	enum eHttpAckStatus
	{
		eHttpAckStatus_WaitHeader,
		eHttpAckStatus_ReceivingChunkedLength,
		eHttpAckStatus_ReceivingChunkedBody,
		eHttpAckStatus_ReceivingBody,
		eHttpAckStatus_Done,
	};
	void SwitchStatus(eHttpAckStatus status);

	struct tagHttpAckInfo
	{
		tagHttpAckInfo()
		{
			mFile = nullptr;
			Reset();
		}
		~tagHttpAckInfo()
		{
			if (mFile)
			{
				fclose(mFile);
				mFile = nullptr;
			}

			auto filePath = mSaveAsFilePath + ".tmp";
			if (File::FileExists(filePath) && File::Length(filePath)==0)
			{
				File::DeleteFile(filePath.c_str());
			}
		}

		void Reset()
		{
			mHttpAckCode = 0;
			mHttpAckStatus = eHttpAckStatus_WaitHeader;
			mContentLength = 0;
			mAckBody.clear();
			mWaitClose = false;

			if (mFile)
			{
				fclose(mFile);
				mFile = nullptr;
			}
		}

		int				mHttpAckCode;
		eHttpAckStatus	mHttpAckStatus;
		DWORD			mContentLength;
		ByteBuffer		mAckBody;
		string			mSaveAsFilePath;
		FILE			*mFile=nullptr;
		ULONGLONG		mStartTick=0;//用来计算下载速度
		bool			mChunked = false;//是否采用Transfer-Encoding: chunked
		bool			mWaitClose = false;//无Content-Length且非chunked时,正文以连接断开为结束标志
		double			mSpeed=0.0f;//KB/秒,仅在下载成功后有效
		bool			mChunkedDoubleCRLF = false;
		ULONGLONG		mChunkedBytes=0;
		ULONGLONG		mChunkedReceivedBytes = 0;
	}mAckInfo;

	string	mUrl;
	bool mSignaled = false;
	bool mReadToClose = false;//SetReadToClose开启,详见tagHttpAckInfo::mWaitClose

	struct tagHttpReqInfo
	{
		string	mHost;
		int		mPort;
		string	mPageUrl;

	}mReqInfo;

	string mHttpAction = "GET";
	ByteBuffer mBodyRawData;
	unordered_map<string, string>  mHeaders;

	std::function<void(const string& url, int error, ByteBuffer& box)> mCB;
	string mTag = "HttpGet";
};

}
}
}
}
