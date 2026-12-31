#include "stdafx.h"
#include "websockethandler.h"
#include "net/channel.h"

namespace Bear {
namespace Core {
namespace Net {
namespace Http {

#define TAG "WebSocketHandler"

WebSocketHandler::WebSocketHandler()
{
	SetObjectName("WebSocketHandler");
	LogV(TAG, "%s,this=%p", __func__, this);
}

WebSocketHandler::~WebSocketHandler()
{
	LogV(TAG,"%s,this=%p", __func__, this);
}

void WebSocketHandler::OnWSHandlerDestroy(Handler*)
{
	Destroy();
}

void WebSocketHandler::OnDestroy()
{
	__super::OnDestroy();

	if (mChannel)
	{
		mChannel->Destroy();
	}
}

void WebSocketHandler::Attach(shared_ptr<Channel> channel)
{
	mChannel = channel;

	if (channel)
	{
		channel->SignalOnSend.connect(this, &WebSocketHandler::OnSend);
		channel->SignalOnReceive.connect(this, &WebSocketHandler::OnReceive);
		channel->SignalOnClose.connect(this, &WebSocketHandler::OnClose);
	}

	mOutbox.SetBufferSize(4 * 1024, 1024 * 1024);
	mWebSocketOutbox.SetBufferSize(4 * 1024, 2 * 1024 * 1024);
}

void WebSocketHandler::OnClose(Channel*)
{
	if (mChannel)
	{
		mChannel->Destroy();
		PostDispose(mChannel);
	}

	SignalOnWebSocketClosed(this);

	Destroy();
}

void WebSocketHandler::Send(Handler*, ByteBuffer& box)
{
	while (1)
	{
		mOutbox.MoveToHead();

		auto bytes = box.length();
		auto maxEatBytes = mOutbox.GetMaxWritableBytes();
		auto eatBytes = MIN(bytes, maxEatBytes);
		if (eatBytes > 0)
		{
			mOutbox.Write(box.data(), eatBytes);
			box.Eat(eatBytes);
		}

		CheckSend();

		if (box.empty() || !mOutbox.empty())
		{
			break;
		}
	}
}

void WebSocketHandler::OnSend(Channel*)
{
	SignalOnWebSocketReadySend(this);
	CheckSend();
}

//向websocket发数据之前要打包
//从websocket收到数据之后要解包
void WebSocketHandler::onWebSocketEncodeData(const uint8_t* ptr, uint64_t len)
{
	auto ret = mWebSocketOutbox.Write((LPBYTE)ptr, (int)len);
	if (ret != len)
	{
		DW("fail %s", __func__);
		Destroy();
	}
}

void WebSocketHandler::CheckSend()
{
	{
		LPBYTE pData = mOutbox.data();
		int len = mOutbox.length();
		if (len > 0)
		{
			WebSocketHeader header;
			header._fin = true;
			header._reserved = 0;
			header._opcode = mSendBinary ? WebSocketHeader::BINARY : WebSocketHeader::TEXT;//这里要设置为TEXT,如果设置为BINARY,则微信小程序中websocket收到数据时，要自行转为string//XiongWanPing(qoder) 2026.12.31 SetSendBinary(true)时改发BINARY
			header._mask_flag = false;
			WebSocketSplitter::encode(header, (uint8_t*)pData, len);//编码数据保存在mWebSocketOutbox
			mOutbox.clear();
		}
	}

	auto& box = mWebSocketOutbox;
	while (box.length() > 0)
	{
		int ret = -1;
		if (mChannel)
		{
			ret = mChannel->Send(box.data(), box.length());
			if (ret > 0)
			{
				box.Eat(ret);
			}
		}

		if (ret <= 0)
		{
			break;
		}
	}
}

void WebSocketHandler::OnReceive(Channel*)
{
	auto channel = mChannel;
	while (channel)
	{
		BYTE buf[1024 * 8];
		int len = sizeof(buf) - 1;
		int ret = channel->Receive(buf, len);
		if (ret == 0)
		{
			channel->Close();
			return;
		}

		if (ret < 0)
		{
			return;
		}

		buf[ret] = 0;
		decode(buf, ret);
	}
}

void WebSocketHandler::onWebSocketDecodePlayload(const WebSocketHeader& header, const uint8_t* ptr, uint64_t len, uint64_t recved)
{
	int x = 0;
	auto type = header._opcode;
	if ((type & TEXT) || (type & BINARY))
	{
		//DV("this=%p,%s", this, (const char*)ptr);
		SignalOnWebSocketRecv(this, (LPBYTE)ptr, (int)len);
	}

	if (type & CLOSE)
	{
		//DV("this=%p,close",this);
		SignalOnWebSocketClosed(this);

		//XiongWanPing(qoder) 2026.12.31 收到close帧按RFC6455回一个close帧并断开信道;此前只发事件不断TCP,
		//浏览器ws.close()的关闭握手悬置,onclose一直不触发,网页点断开像没反应;信道断开后OnClose还有兜底清理
		if (mChannel)
		{
			BYTE ack[2] = { 0x88, 0x00 };//fin+opcode close,空载荷,服务端->客户端不掩码
			mChannel->Send(ack, sizeof(ack));
			mChannel->Close();
		}
	}
}

string WebSocketHandler::peer() {
	if (mChannel) {
		return mChannel->GetPeerDesc();
	}

	return "";
}

}
}
}
}
