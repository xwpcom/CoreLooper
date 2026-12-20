#include "stdafx.h"
#include "httpformfield_file.h"
#include "FileUploadManager.h"
#include "httppostcommandhandler.h"
#include "libhttp/httptool.h"

using namespace Bear::Core;

namespace Bear {
namespace Core {
using namespace FileSystem;

namespace Net {
namespace Http {

static const char* TAG = "HttpFormField_File";

HttpFormField_File::HttpFormField_File()
{
	mFile = nullptr;
}

HttpFormField_File::~HttpFormField_File()
{
	Close();
}

void HttpFormField_File::Close()
{
	if (mFile)
	{
		fclose(mFile);
		mFile = nullptr;

		if (mDataReady)
		{
			if (File::FileExists(mFilePath.c_str()))
			{
				File::DeleteFile(mFilePath.c_str());
			}

			File::rename(mFilePathTmp.c_str(), mFilePath.c_str());

			{
				auto obj = _Object(FileUploadManager, "FileUploadManager");
				if (obj)
				{
					string httpAck;
					obj->OnUploadFile(mFilePath, mParams, httpAck);

					if(!httpAck.empty() && mHttpPostCommandHandler)
					{
						mHttpPostCommandHandler->setAck(httpAck);
					}
				}
			}
		}
		else
		{
			//自动删除无效的数据
		}
	}
}

int HttpFormField_File::Input(LPBYTE data, int dataLen)
{
	if (!mFile)
	{
		//mFieldName中可能也带有子目录

		/*
		XiongWanPing(qoder) 2026.12.20
		mFileName来自url参数,mFieldName来自multipart里的name="...",两者都由对端控制,
		原来直接拼进路径,"..\\..\\x"就能写到folder之外。这里统一削成安全basename,
		所有走本类的上传路由一起收口;削不出名字就退化成字段名不可用的固定名。
		*/
		string name = HttpTool::SafeRelPath(mFileName.empty() ? mFieldName : mFileName);
		if (name.empty())
		{
			LogW(TAG, "unsafe file name,fallback to unnamed,fieldName=[%s],fileName=[%s]", mFieldName.c_str(), mFileName.c_str());
			name = "unnamed";
		}

		string  fullFilePath = mFolder + "/" + name;

		File::CreateFolderForFile(fullFilePath.c_str());
		mFilePath = fullFilePath;
		mFilePathTmp = fullFilePath + ".tmp";
		if (mRangeStart == 0)
		{
			mFile = fopen(mFilePathTmp.c_str(), "wb");
		}
		else
		{
			mFile = fopen(mFilePathTmp.c_str(), "a+b");
		}
	}

	if (mFile)
	{
		static int idx = -1;
		++idx;
		int ret = dataLen;
		//if (idx == 0)
		{
			ret = (int)fwrite(data, 1, dataLen, mFile);
		}

		if (ret == dataLen)
		{
			return 0;
		}
		else
		{
			LogW(TAG,"fail fwrite,dataLen=%d,ret=%d,error=%d", dataLen, ret, errno);
		}
	}
	else
	{
		int x = 0;
	}

	return -1;
}

void HttpFormField_File::SetDataReady(bool ready)
{
	__super::SetDataReady(ready);

	if (ready)
	{
		Close();
	}
}

void HttpFormField_File::OnPostFail()
{
	//不要删除已下载的部分文件，可用于支持断点继传
}

}
}
}
}
