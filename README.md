# 无人深空实时背包（Mac 原生版）

在游戏运行时查看、修改外骨骼背包、飞船、多用途工具、载具、货船和货船贮藏箱里的物品。只适用于 Steam 的 Mac 原生版、苹果芯片。

## 使用

1. 编译：`make`
2. 在 Steam 里打开游戏的“属性 → 通用 → 启动选项”，填入：
   `"/你放项目的位置/nms-live-editor/launch" %command%`
3. 从 Steam 启动游戏并进入存档，用浏览器打开 <http://127.0.0.1:17777>

停用：清空启动选项即可，游戏文件从未被改动。

## 显示哪些栏目

跟随游戏内的物品界面，由游戏自己的判断函数决定：

- 外骨骼背包、所有飞船、所有多用途工具：始终显示，正在使用的标“当前”。
- 载具：只显示当前选用、并且已召唤出来的那一辆。
- 货船：拥有货船后显示。
- 贮藏箱：列在货船页下方，只列货船上已建造的；离货船太远时，游戏里不显示，这里也不显示。

## 存档备份

每次启动游戏前，自动把存档复制到 `backups/年月日-时分秒/`，保留最近 20 份。
恢复方法：退出游戏，把备份里的 `st_…` 文件夹覆盖回 `~/Library/Application Support/HelloGames/NMS/`。

## 工作方式

- `launch`：备份存档，带着模块启动游戏；模块缺失或备份失败时，不带模块正常启动。
- `build/nmslive.dylib`：在游戏每帧更新时，调用游戏自己的函数增改物品，并在本机提供面板。启动时自检，与游戏版本对不上就停用读写。
- `web/`：面板和中文物品库。

日志在 `~/Library/Logs/nms-live-editor.log`。

## 维护

- `make test`：用模拟游戏做离线测试，不接触真实游戏和存档。
- `python3 -I tools/check_game.py`：游戏更新后先跑，不启动游戏就能判断是否仍兼容。
- `python3 -I tools/build_items.py`：更新中文物品库。

## 参考与许可

- 启动时加载模块的做法参考 [project-astro](https://github.com/dantnad/project-astro)（MIT）。
- 数据结构参考 [NMS.py](https://github.com/monkeyman192/NMS.py)（MIT），并按 Mac 版实际程序重新核对。
- `web/items.json` 由 [NMSE](https://github.com/vectorcmdr/NMSE)（AGPL-3.0）的资料生成；若公开发布本项目，需遵守该许可。
