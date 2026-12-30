"""把本机“无人深空助手”（NMSAssistant）里的拦截机模型复制到 web/ships/，找拦截机页面才画得出飞船的样子。
模型、贴图和查看器是助手与游戏的资源，只供本机使用，已在 .gitignore 里排除，不要提交或分发。
用法：python3 -I tools/copy_ships.py [助手安装目录]；不给目录就到 CrossOver 的各个容器里找。只读助手目录，不改动它。"""
import glob, json, os, shutil, sys

UI = "data/flutter_assets/assets/ui"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "web/ships")
FILES = [*("faunaUniversal/" + f for f in ("viewer.html", "viewer.js", "source-placement.js", "minimal-black.css", "catalogue.json",
                                           "ship-reflection.glsl", "ship-inventory-output.glsl", "ship-environment.png")),
         "faunaColour/seeded/texture-generator.js",
         *("systemShips/detail/" + f for f in ("assemble.js", "material.js", "project.js", "seed-worker.js", "seed.js", "robot.json"))]

def main():
    found = sys.argv[1:2] or glob.glob(os.path.expanduser("~/Library/Application Support/CrossOver/Bottles/*/drive_c/Program Files*/NMSAssistant"))
    src = next((p for p in (os.path.join(f, UI) for f in found) if os.path.isfile(os.path.join(p, FILES[-1]))), None)
    if not src: sys.exit("没找到带飞船模型的 NMSAssistant，请把它的安装目录写在命令后面")
    with open(os.path.join(src, FILES[-1]), encoding="utf-8") as f: robot = json.load(f)
    detail = "systemShips/detail/"
    want = {*FILES, "shipPartThumbnails/robot.json", *(detail + f"geometry/{h}.bin" for _, h in robot["groups"]), *(detail + f"textures/{h}.png" for h in robot["images"])}
    with open(os.path.join(src, "shipPartThumbnails/robot.json"), encoding="utf-8") as f: want |= {"shipPartThumbnails/" + os.path.basename(v) for v in json.load(f).values()}
    lost = sorted(f for f in want if not os.path.isfile(os.path.join(src, f)))
    if lost: sys.exit(f"助手里缺 {len(lost)} 个文件，可能版本不同，没有复制：" + "、".join(lost[:5]))
    new = OUT + ".new"
    shutil.rmtree(new, ignore_errors=True)
    for f in sorted(want):
        os.makedirs(os.path.dirname(os.path.join(new, f)), exist_ok=True)
        shutil.copyfile(os.path.join(src, f), os.path.join(new, f))
    shutil.rmtree(OUT, ignore_errors=True)
    os.rename(new, OUT)
    print(f"已复制 {len(want)} 个文件，{sum(os.path.getsize(os.path.join(OUT, f)) for f in want) / 1e6:.0f} 兆，到 web/ships/")

main()
