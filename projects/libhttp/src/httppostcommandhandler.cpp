#include "stdafx.h"
#include "httppostcommandhandler.h"
#include "libhttp/postjsonmanager.h"

using namespace Bear::Core;
namespace Bear {
namespace Core {
namespace Net {
namespace Http {

static const char* TAG = "HttpPostCommandHandler";

HttpPostCommandHandler::HttpPostCommandHandler()
{
	mInboxBody.SetBufferSize(16 * 1024, 1024 * 1024 * 16);
	LogV(TAG, "%s(%p)",__func__,this);
}

HttpPostCommandHandler::~HttpPostCommandHandler()
{
	LogV(TAG, "%s(%p)", __func__, this);
}

int HttpPostCommandHandler::Init(shared_ptr<HttpHeader> header)
{
	mHeader = header;
	return 0;
}

void HttpPostCommandHandler::OnFinishRecvData(int error)
{
	//DV("OnFinishRecvData,error=%d",error);

	if (error == 0)
	{
#ifdef _DEBUG
		for (auto iter = mFields.begin(); iter != mFields.end(); ++iter)
		{
			ASSERT((*iter)->IsDataReady());
		}
#endif
	}
	else
	{
		for (auto iter = mFields.begin(); iter != mFields.end(); ++iter)
		{
			(*iter)->OnPostFail();
		}
	}
}

//子类可根据fieldName来创建HttpFormField子类,进行不同的处理
shared_ptr<HttpFormField> HttpPostCommandHandler::CreateField(const string & fieldName)
{
	auto obj = make_shared<HttpFormField>();
	obj->SetConfig(mWebConfig);
	return obj;
}

int HttpPostCommandHandler::BeginField(const string & fieldName, int rangeStart)
{
	ASSERT(!mCurrentField);

	mCurrentField = CreateField(fieldName);
	//XiongWanPing(qoder) 2026.12.20 子类判定参数非法而返回空时,这里必须挡住,
	//否则下面两行就是空指针解引用(ASSERT在release下不存在)
	if (!mCurrentField)
	{
		LogW(TAG, "CreateField return null,field=[%s]", fieldName.c_str());
		return -1;
	}
	mCurrentField->setHttpPostCommandHandler(this);

	mCurrentField->InitField(mHeader, fieldName, rangeStart);

	return 0;
}

int HttpPostCommandHandler::EndField()
{
	if (mCurrentField)
	{
		mCurrentField->SetDataReady();
		mFields.push_back(mCurrentField);
		mCurrentField = nullptr;
	}
	else
	{
		ASSERT(FALSE);
		return -1;
	}

	return 0;
}

HttpFormField::eResult HttpPostCommandHandler::Input(ByteBuffer& inbox)
{
	if (mCurrentField)
	{
		HttpFormField::eResult ret = mCurrentField->Input(inbox);
		return ret;
	}

	//XiongWanPing(qoder) 2026.12.20
	//multipart分支(mContentLength==0)走到这里说明BeginField把字段挡住了,
	//补一个丢弃型字段把body消费到boundary,否则连接会一直卡在NeedMoreData
	//简单body分支(mContentLength>0)不能补,它本来就靠空指针走下面的json处理
	if (mContentLength == 0)
	{
		mCurrentField = make_shared<HttpFormField_Discard>();
		mCurrentField->setHttpPostCommandHandler(this);
		mCurrentField->InitField(mHeader, "");
		return mCurrentField->Input(inbox);
	}

	{
		auto data = inbox.data();
		auto bytes = inbox.length();
		
		int eat = MAX(0,mContentLength - mInboxBody.length());
		eat = MIN(bytes, eat);
		if (eat > 0)
		{
			mInboxBody.Write(data, eat);
			mInboxBody.MakeSureEndWithNull();
			inbox.Eat(eat);

			if (mInboxBody.length() == mContentLength)
			{
				data = mInboxBody.data();
				bytes = mInboxBody.length();

				auto& header = mHeader->GetHeader();
				auto& name = header.mUri;
				{
#ifdef _CONFIG_ANDROID
					/*
					2021.03.04
					采用目前最新的AndroidStudio4.1.2
					在liblift.so中定义的PostJsonManager子类,
					在libhtt.so中能搜索到Handler,但dynamic_pointer_cast到PostJsonManager时返回nullptr
					vs2019没有此问题
					感觉是as的bug?

					临时解决办法:c style cast
					*/
					//LogV(TAG, "PostJsonManager=%p",obj?obj.get():nullptr);
					auto obj2 = _Object(Handler, "PostJsonManager");
					//LogV(TAG, "Handler.PostJsonManager=%p", obj2 ? obj2.get() : nullptr);
					PostJsonManager* obj = nullptr;
					if (obj2)
					{
						obj = (PostJsonManager*)obj2.get();
					}
#else
					auto obj = _Object(PostJsonManager, "PostJsonManager");
#endif					
					if (obj)
					{
						//LogV(TAG, "%s#3", __func__);
						//LogV(TAG, "try handler json:%s", name.c_str());
						auto handler = obj->CreatePostJsonHandler(name);
						if (handler)
						{
							handler->setHttpRequest(mHttpRequest);

							//LogV(TAG, "%s#4", __func__);
							obj->AddChild(handler);

						#ifdef _MSC_VER_DEBUGx
							if (mInboxBody.length() > 100 * 1024)
							{
								File::Dump(mInboxBody, "d:/test.bin");
							}
						#endif

							const char *data = (char*)mInboxBody.data();
							if (!data || !data[0])
							{
								data = "";
							}

							/*
							2024.06.11
							雷达
REALAIRHEIGHT=LackEnergy
MODEL=80G_Radar
SID=610023000850465236353020
VER=202406011

							*/

							string dataText;
							DynamicJsonBuffer jBuffer;
							if (data[0] != '{' && data[0] != '[')
							{
								string text = data;
								StringTool::Replace(text, "\r\n", "\n");

								vector<tagNameValue> items;
								StringParam::ParseItems(text, items, "\n", "=");

								auto& json = jBuffer.createObject();
								for (auto& item : items)
								{
									json[item.name] = item.value;
								}

								json.printTo(dataText);
							}
							else
							{
								dataText = data;
							}

							auto& json = jBuffer.parseObject(dataText);
							auto ok = json.success();
							string ackJson = handler->ProcessJson(json);
							if (!ackJson.empty())
							{
								mAck = StringTool::Format(
									"HTTP/1.1 200 OK\r\n"
									"Content-Type: application/json;charset=UTF-8\r\n"
									"Content-Length: %d\r\n"
									"\r\n"
									"%s"
									, (int)ackJson.length()
									, ackJson.c_str()
								);
							}

							handler->Destroy();
						}
					}
				}

				if (mAck.empty())
				{
					DynamicJsonBuffer jBuffer;
					auto& json = jBuffer.createObject();
					{
						json["error"] = -1;
						json["desc"] = StringTool::Format("no found json handler(%s)",name.c_str());
					}
					string jsonText;
					json.printTo(jsonText);

					mAck = StringTool::Format(
						"HTTP/1.1 200 OK\r\n"
						"Content-Type: application/json;charset=UTF-8\r\n"
						"Content-Length: %d\r\n"
						"\r\n"
						"%s"
						, (int)jsonText.length()
						, jsonText.c_str()
					);
				}

				return HttpFormField::eResult_Finish;
			}
		}
	}

	return HttpFormField::eResult_NeedMoreData;
}

string HttpPostCommandHandler::GetAck()
{
	return mAck;
}

}
}
}
}
