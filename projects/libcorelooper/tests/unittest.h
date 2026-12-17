#pragma once
using namespace std;

/*
XiongWanPing(qoder) 2026.12.17
M2:删除TestHandler::ShortcutEx。它只是Handler::Shortcut的模板包装,
而shortcut子系统在维护代码中已无调用点(唯一使用者是不再维护的projects.oem/libvideophone),
已随Handler::Shortcut/RegisterShortcut一并移除。
本头文件保留,因为unittest.cpp与unittest.study.cpp都include它。
*/
