#pragma once

#include <mysql.h>
namespace Database {
class MySqlRes;


struct DB_EXPORT tagDBInfo
{
	tagDBInfo()
	{
		Reset();
	}

	void Reset()
	{
		mIP.clear();
		mPort = 0;
		mUser.clear();
		mPassword.clear();
		mDBName.clear();
	}

	string mIP;
	int mPort;
	string mUser;
	string mPassword;
	string mDBName;
};

enum eMySqlError
{
	eMySqlError_Fail=-1,
	eMySqlError_OK=0,
	eMySqlError_MySqlNoInstall,
	eMySqlError_FileOperationFail,
	eMySqlError_AccessMySqlFail,

};

//XiongWanPing 2011.02.22
//封装mysql中的MYSQL
class DB_EXPORT MySql
{
public:
	MySql();
	virtual ~MySql();

	int Connect(const char * server, const char * user, const char * password, const char * database,int port=0);
	bool IsConnect();
	int ping();
	int autocommit(bool autoMode=true);
	int commit();

	LONGLONG GetLastInsertId(const string& fieldName);
	MYSQL_RES* Query(const string& sql)
	{
		return Query(sql.c_str());
	}
	MYSQL_RES *Query(const char *sql,bool reportError=true);
	void Execute(const char *sql, bool reportError = true);
	void Execute(const std::string& sql, bool reportError = true)
	{
		Execute(sql.c_str(),reportError);
	}
	DWORD GetAffectedRows()const;

	void Disconnect();

	int SetBin(const char *pszSQL,LPBYTE pData,ULONG cbData);
	int GetBin(const char *pszSQL,LPBYTE pData,ULONG cbData);

	//XiongWanPing(qoder) 2026.12.20
	//防注入:P1 按当前连接字符集转义任意字符串(长度版,内部含\0也能正确处理)
	//返回值:TRUE=走mysql_real_escape_string;FALSE=未连接,退化为内置保守转义(结果仍然安全)
	//注意:转义结果不含引号,只能用在引号内部,不能用在表名/列名等标识符位置
	bool Escape(const string& raw, string& escaped);
	//防注入:P1 直接返回带单引号的SQL字符串字面量,可替换Format里的'%s'
	//写法:Format("... values(%s)", EscapeQuote(text).c_str())
	string EscapeQuote(const string& raw);
	//防注入:P3 表名/列名/库名无法用占位符参数化,只能白名单:首字符字母或下划线,其余限[A-Za-z0-9_]
	static bool IsSafeIdent(const string& name, int maxLen = 64);

	static CString getMySqlAppPath(CString server, int port, CString user, CString password);
	static CString GetMySQLAppPath();
	static CString GetMySQLVersion();
	static const char* GetErrorDesc(eMySqlError err);

	static BOOL DropDatabase(const char* server, int port, const char* user, const char* password, const char* database);
	static BOOL CreateDatabase(const char* server, int port, const char* user, const char* password, const char* database);
	static eMySqlError ImportDatabase(const char* server, int port, const char* user, const char* password,
		const char* database, const char* dbSQLFile, const char* TestTable = NULL);

public:
	void SetUtf8();

	MYSQL		*m_pMySql=nullptr;
	DWORD		m_dwTickKeepAlive;

	static CString	m_mysqlAppPath;
};
}
