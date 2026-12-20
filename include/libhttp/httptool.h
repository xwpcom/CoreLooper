#pragma once
#include "base/namevalue.h"

namespace Bear {
namespace Core {
namespace Net {
namespace Http {
//XiongWanPing 2013.06.08
class HTTP_EXPORT HttpTool
{
public:
	static bool is_valid_path(const std::string& path);
	static int GetInt(std::string request, const char *name, int defaultValue = 0)
	{
		return GetInt(request.c_str(), name, defaultValue);
	}
	static int GetInt(const char *request, const char *name, int defaultValue = 0);
	static std::string  GetString(const char *request, const char *name, std::string  defaultValue = "");
	static void EscapeUrlString(char* psz);
	static std::string  GetUriExt(std::string  uri);
	static std::string  GetContentType(std::string  ext);
	static int ParseUrlParam(const char *pszUrl, std::string & uri, Core::NameValue& params);
	static int ParseUrlParam(std::string url, std::string & uri, Core::NameValue& params)
	{
		return ParseUrlParam(url.c_str(), uri, params);
	}
	static int ParseCookie(const char *pszCookie, Core::NameValue& cookies);
	static time_t ParseIfModifiedSince(const char *str);
	static time_t ParseIfModifiedSince(std::string sz)
	{
		return ParseIfModifiedSince(sz.c_str());
	}
	static int GetBasicAuthInfo(const char *request, std::string & usr, std::string & pwd);
	static BOOL IsSupportHttpMethod(const char *pszCmd);
	static BOOL IsSupportHttpMethod(std::string cmd)
	{
		return 	IsSupportHttpMethod(cmd.c_str());
	}
	static bool CheckFileCache(std::string  szFileName, time_t if_modified_since, std::string & szLastModifiedTime);

	static std::string  encodeURIComponent(std::string  value);
	static int ParseUrl(const std::string & url, std::string & host, int& port, std::string & pageUrl,bool *useHttps=nullptr);
	static bool isHttps(const std::string& url);

	static int Test();
	static std::string  Mid(const std::string & sz, const std::string & after, const std::string & before);

	/*
	XiongWanPing(qoder) 2026.12.20
	请求参数拼进落盘路径之前的白名单校验。
	uid这类做目录名,必须严格:只允许字母数字下划线连字符,否则".."或"/"能把文件写到目标目录之外。
	*/
	static bool IsSafeName(const std::string& name, int maxLen = 32);

	//对端可控的文件名/字段名会拼进落盘路径,这里按段清洗:
	//保留正常的子目录(有上传依赖mFieldName带目录),但空段、"."、".."和以点开头的段一律丢掉,控制字符剔掉
	//返回空表示这个名字不可用,调用方要自己兜底
	static std::string SafeRelPath(const std::string& name, int maxLen = 128);
};
}
}
}
}