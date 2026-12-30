#pragma once
#include <string>
// 从游戏安装目录的资源包里取一个文件。name 是小写、用斜杠分隔的资源路径。只读，不改动游戏文件；可以在任意线程调用。
// 取不到时返回 false，why 里是原因
bool gameFile(const std::string &name, std::string &out, std::string &why);
