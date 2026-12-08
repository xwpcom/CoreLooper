#include "stdafx.h"
#include "core/base/shelltool.h"
#include "include/swd.h"
using namespace Bear::Core;

/*

可用GetId来定时检测当前是否连接上jlink设备,能实时生效
当没插swd设备，或者拔出设备时,GetId马上返回0或-1
当插了设备时,GetId返回样本:GetId=731911287

*/

static const char* TAG = "swd";

int Swd::initApi()
{
	//加载和 exe 同目录的 JLinkARM.dll(随程序一起打包),不绑定本机 SEGGER 安装路径,
	//车间机器不装 J-Link 也能跑。打包时要放内置 GD32F425 原生算法的新版,
	//老版不认识 GD32F425,只能退回 JLinkDevices.xml 里的通用 FLM,烧录慢约3倍
	auto file = ShellTool::GetAppPath() + "/JLinkARM.dll";
	//用完整路径+ALTERED_SEARCH_PATH,让 DLL 的依赖项也从它自己所在目录找,不受当前工作目录影响
	auto hModule = LoadLibraryExA(file.c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
	if (!hModule)
	{
		//从其它目录启动 exe 时取不到,退回默认搜索顺序
		LogW(TAG, "no found %s, fallback to default search", file.c_str());
		file = "JLinkARM.dll";
		hModule = LoadLibraryA(file.c_str());
	}
	if (!hModule)
	{
		LogW(TAG, "no found:%s", file.c_str());
		return -1;
	}

	#define ITEM(fn) JLink.fn  = (JLINK_##fn)GetProcAddress(hModule, "JLINK_"#fn);if(!JLink.fn){LogW(TAG,"no found %s","JLINK_"#fn);return -1;}
	#include "include/swd.api.inl"
	#undef ITEM

	//JLink.SetLogFile((ShellTool::GetAppPath()+"/jlink.log").c_str());

	//打印实际生效的 DLL 和版本,便于确认是否真的用上了新版
	{
		char dllPath[MAX_PATH] = { 0 };
		GetModuleFileNameA(hModule, dllPath, sizeof(dllPath));
		LogV(TAG, "JLinkARM=[%s],dllVer=0x%04x", dllPath, JLink.GetDLLVersion());
	}

	return 0;
}

/*
JLinkARM.dll 取和 exe 同目录的那份,随程序一起打包,不依赖本机是否安装 SEGGER J-Link
Devices 和 JLinkDevices.xml 也放在运行目录中,由 JLinkManager 用
JLinkDevicesXMLPath 命令显式指到 jlink 子目录(华大 HC32F46x 等自建条目靠它)
*/
int Swd::init()
{
	auto ret=initApi();
	if (ret) {
		return ret;
	}

#if 0
	auto ret = JLink.Open();
	LogV(mTag, "open ret=%d,isOpen=%d", ret, JLink.IsOpen());
	//ok=mJLink.Connect();
	//LogV(mTag, "connect ok=%d", ok);
	//auto hwVer = JLink.GetHardwareVersion();
	//LogV(TAG, "hwVer=0x%04x", hwVer);

	/*
	device是JLinkDevices.xml中对应的芯片Name
	比如我们二代地埋网关用的是HC32F460,在JLinkDevices.xml可找到<ChipInfo Vendor="HDSC" Name="HC32F46x" 
	*/
	auto device = "HC32F46x";
	auto cmd = string("device = ") + device;
	JLink.ExecCommand(cmd.c_str(), 0, 0);//这里不选芯片的话，jlink dll会自动弹出芯片选择框

	JLink.TIF_Select(JLINK_TIF_SWD);
	JLink.SetSpeed(4000); //speed,khz
	JLink.Connect();
	if (JLink.IsConnected()) {
		LogV(mTag, "is connected");
	}
	else 
	{
		LogW(mTag, "is NOT connected");
	}

	BYTE buf[64] = { 0 };
	int bytes = sizeof(buf);
	ret = JLink.ReadMem(0, bytes, buf);
	auto hex=ByteTool::ByteToHexChar(buf, bytes,"%02X",16);
	LogV(mTag, "readFlash#1");
	LogV(mTag, "%s",hex.c_str());
	/*
	LogV(mTag, "erase chip#begin");
	JLink.EraseChip();//test ok,速度很快,不占用时间,erase之后用J-Flash可看到所有数据都变成0xFF
	//不需要单独调用擦除,
	//BeginDownload+WriteMem+EndDownload就能写flash,它内部会自动处理擦除
	LogV(mTag, "erase chip#end");
	*/
	if (0)
	{
		for (int i = 0; i < sizeof(buf); i++)
		{
			buf[i] = (i % 0xFF)+0x20;
		}

		JLink.BeginDownload(0);
		LogV(mTag, "writeFlash");
		ret = JLink.WriteMem(0, bytes, buf);//本行只是写数据到dll缓存
		ret=JLink.EndDownload();//这里才是烧录到硬件flash
		LogV(mTag, "writeFlash ret=%d",ret);

		LogV(mTag, "readFlash");
		memset(buf, 0, sizeof(buf));
		ret = JLink.ReadMem(0, bytes, buf);
		hex = ByteTool::ByteToHexChar(buf, bytes, "%02X", 16);
		LogV(mTag, "%s", hex.c_str());
	}
#endif

	return 0;
}
