#pragma once

class MainLooper :public Bear::Core::MainLooperBase
{
	SUPER(MainLooperBase)
public:
	MainLooper();

protected:
	void OnCreate();

};
