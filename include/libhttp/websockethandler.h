#pragma once
#include "websocketsplitter.h"
#include "net/channel.h"

namespace Bear {
namespace Core {
namespace Net {
namespace Http {

//XiongWanPing 2019.06.06
class HTTP_EXPORT WebSocketHandler :public Handler, public WebSocketSplitter
{
	SUPER(Handler);
public:
	WebSocketHandler();
	~WebSocketHandler();
	sigslot::signal3<Bear::Core::Handler*, LPBYTE, int>	SignalOnWebSocketRecv;
	sigslot::signal1 <Bear::Core::Handler*>			SignalOnWebSocketClosed;
	sigslot::signal1<Handler*>				SignalOnWebSocketReadySend;
	virtual void Send(Handler*, ByteBuffer& box);
	//XiongWanPing(qoder) 2026.12.31 默认仍发TEXT(小程序兼容);需要传裸字节(如终端数据)时置为true则发BINARY帧
	void SetSendBinary(bool binary)
	{
		mSendBinary = binary;
	}
	void OnWSHandlerDestroy(Handler*);
	void Attach(shared_ptr<Channel> channel);
	string peer();

protected:
	virtual void OnClose(Channel*);
	virtual void OnSend(Channel*);
	virtual void OnReceive(Channel*);

	void CheckSend();
	void OnDestroy();

	void onWebSocketDecodePlayload(const WebSocketHeader& header, const uint8_t* ptr, uint64_t len, uint64_t recved);
	void onWebSocketEncodeData(const uint8_t* ptr, uint64_t len);

	shared_ptr<Channel>	mChannel;

	ByteBuffer mOutbox;
	ByteBuffer mWebSocketOutbox;//存放由onWebSocketEncodeData编码后的数据，直接发给对方websocket接收
	bool mSendBinary = false;
};


}
}
}
}
