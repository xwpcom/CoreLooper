#include "stdafx.h"
#include "PostHandler_UploadPicture.h"
#include "libhttp/httptool.h"
using namespace Bear::Core;
namespace Bear {
namespace Core {
namespace Net {
namespace Http {

static const char* TAG = "postHandler";

//XiongWanPing(qoder) 2026.12.20
//落盘参数非法时回给设备的应答:整段HTTP应答,和FileUploadManagerJJY::OnUploadFile同一定式
static string BadParamAck()
{
	const char* body = "{\"error\":-1,\"desc\":\"bad param\"}";
	return StringTool::Format(
		"HTTP/1.1 200 ok\r\n"
		"Content-Type: application/json; charset=UTF-8\r\n"
		"Connection: close\r\n"
		"Content-Length: %d\r\n\r\n"
		"%s"
		, (int)strlen(body)
		, body
	);
}

PostHandler_UploadPicture::PostHandler_UploadPicture()
{

}

PostHandler_UploadPicture::~PostHandler_UploadPicture()
{

}

shared_ptr<HttpFormField> PostHandler_UploadPicture::CreateField(const string & fieldName)
{
	NameValue& param = mHeader->GetHeader().mUrlParams;
	auto obj = make_shared<HttpFormField_File>();
	//XiongWanPing(qoder) 2026.12.20 uid直接拼进目录,必须过白名单
	//uid不合法时丢掉这张图,别让".."把文件写到media根外面
	auto uid = param.GetString("uid");
	if (!HttpTool::IsSafeName(uid))
	{
		LogW(TAG, "invalid uid[%s]", uid.c_str());
		setAck(BadParamAck());
		return make_shared<HttpFormField_Discard>();
	}

	string  folder = StringTool::Format("%s/pictures/%s", mWebConfig->mMediaRootPath.c_str(), uid.c_str());
	obj->SetFolder(folder);
	return obj;
}

/*
XiongWanPing 2021.07.12
t21 camera上传图片
参数
uid

约定保存位置
mediaRoot/pictures/uid/yyyy-mm/dd/yyyy-mm-dd hhMMss.jpg
*/

PostHandler_UploadFile::PostHandler_UploadFile()
{
}

PostHandler_UploadFile::~PostHandler_UploadFile()
{
}

/*
2022.06.17
todo:这个要做成可扩展的
*/
shared_ptr<HttpFormField> PostHandler_UploadFile::CreateField(const string& fieldName)
{
	/*
	if (fieldName != "file")
	{
		return make_shared<HttpFormField>();
	}
	*/

	string  folder;
	auto obj = make_shared<HttpFormField_File>();

	NameValue& params= mHeader->GetHeader().mUrlParams;
	auto tag = params.GetString("tag");
	auto uid = params.GetString("uid");

	/*
	XiongWanPing(qoder) 2026.12.20
	除gxCsv外,uid都会拼进落盘目录,原来直接拼的话"uid=../../.."能把文件写到media根之外,
	所以先过白名单。非法时返回丢弃型字段,不能return nullptr(BeginField会接着解引用)。
	*/
	if (tag != "gxCsv" && !HttpTool::IsSafeName(uid))
	{
		LogW(TAG, "invalid uid[%s],tag=[%s]", uid.c_str(), tag.c_str());
		setAck(BadParamAck());
		return make_shared<HttpFormField_Discard>();
	}

	if (tag == "cameraSnap")
	{
		obj->params().Set("tag", tag);
		obj->params().Set("uid", uid);

		auto date= params.GetString("date");// yyyymmdd
		if (date.length() <  8)
		{
			LogW(TAG, "invalid date[%s]",date.c_str());
			setAck(BadParamAck());
			return make_shared<HttpFormField_Discard>();
		}

		/*
		date为空时,date.substr(0,4)运行不会报错
		而date.substr(4, 2)会导致crash
		*/

		//auto time = params.GetString("time");//hhMMss
		LogV(TAG, "uid=%s", uid.c_str());

		auto dateFolder = StringTool::Format("%s-%s-%s"
			, date.substr(0,4).c_str() 
			,date.substr(4, 2).c_str()
			, date.substr(6, 2).c_str()
		);
		folder = StringTool::Format("%s/%s/%s"
			, mWebConfig->mMediaRootPath.c_str()
			,uid.c_str()
			,dateFolder.c_str()
		);

		auto fileName = params.GetString("fileName");
		obj->SetFileName(fileName);
	}
	else if (tag == "jcamSnap")
	{
		/*
		XiongWanPing(qoder) 2026.12.27
		jcam设备上报抓拍(小程序手工触发):目录和文件名仍一律平台按服务器时间生成,
		不采信设备传来的fileName(防穿越),也不采信设备时间(有设备在2026年上报2028年的数据).
		落盘结构与生态流量cameraSnap同款:<mediaRoot>/<uid>/yyyy-mm-dd/yyyy-mm-dd hhMMss.jpg,
		小程序的历史页/文件夹浏览与老设备完全一致,不用特判.
		手工拍照量小,由运维手工定期清理,不进jcam日期树的自动保留策略.
		同秒重传按覆盖处理,与cameraSnap的既有行为一致.
		*/
		obj->params().Set("tag", tag);
		obj->params().Set("uid", uid);

		auto t = tagTimeMs::now();
		folder = StringTool::Format("%s/%s/%04d-%02d-%02d"
			, mWebConfig->mMediaRootPath.c_str()
			, uid.c_str()
			, t.year, t.month, t.day
		);
		auto fileName = StringTool::Format("%04d-%02d-%02d %02d%02d%02d.jpg"
			, t.year, t.month, t.day, t.hour, t.minute, t.second
		);
		obj->SetFileName(fileName);
	}
	else if (tag == "mcuLog")
	{
		folder = StringTool::Format("C:/iot/web/firmware/mcu/mcuLog/%s", uid.c_str());
		auto fileName = params.GetString("fileName");
		obj->SetFileName(fileName);
	}
	else if (tag == "file")
	{
		//XiongWanPing(qoder) 2026.12.31 mParams不会自动带上url参数,只有显式Set的才会传到OnUploadFile;
		//不set则FileUploadManagerJJY收到空tag,走不进file分支,ack为空,浏览器上传会卡在等应答
		obj->params().Set("tag", tag);
		obj->params().Set("uid", uid);
		folder = StringTool::Format("C:/iot/web/file/%s", uid.c_str());
		auto fileName = params.GetString("fileName");
		obj->SetFileName(fileName);
	}
	else if (tag == "rtspSnap")
	{
		obj->params().Set("tag", tag);
		obj->params().Set("uid", uid);

		folder = StringTool::Format("C:/iot/web/rtspSnap/%s", uid.c_str());
		auto fileName = params.GetString("fileName");
		obj->SetFileName(fileName);
	}
	else if (tag == "gxCsv")
	{
		obj->params().Set("tag", tag);
		auto id = params.GetString("id");
		obj->params().Set("id", id);

		folder = StringTool::Format("C:/iot/web/gx");
		auto t = tagTimeMs::now();
		auto fileName = StringTool::Format("%d%02d%02d_%02d%02d%02d.csv",t.year,t.month,t.day,t.hour,t.minute,t.second);
		obj->SetFileName(fileName);
	}
	else
	{
		folder = StringTool::Format("%s/pictures/%s", mWebConfig->mMediaRootPath.c_str(), uid.c_str());
	}

	obj->SetFolder(folder);
	return obj;
}

}
}
}
}
