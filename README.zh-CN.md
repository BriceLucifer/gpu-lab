# linear-gpu-lab

[English](README.md) · **中文** · **教程网站：<https://bricelucifer.github.io/gpu-lab/>**（中文、英文或中英对照）

<img src="guide/img/globe.gif" width="320" alt="TinyGPU v2 在仿真里渲染 NASA Blue Marble 地球"> <img src="guide/img/fpga_earth.gif" width="320" alt="FPGA 级 GPU 渲染带光照和纹理的地球">

一个动手做 GPU 硬件的实验室。它从一颗真实流片的 3D GPU 出发：Matt Pongsagon 的
[TinyGPU v2](https://github.com/pongsagon/tt_um_pongsagon_tinygpu_v2)（Tiny Tapeout 芯片：24 根引脚、
25 MHz、约 24 万个晶体管）。用 Verilator 在电脑上逐时钟运行它的 Verilog，然后继续往下走：读懂它、
改造它、给它提速，最后从白纸开始设计新的芯片。所有硬件都是 Verilog，周围的一切（CPU、内存芯片、
显示器、手柄）都用 C++ 模拟。

| 章节 | 做什么 | 亮点 |
|---|---|---|
| [1 · GPU 是怎么做的](https://bricelucifer.github.io/gpu-lab/gpu.html?lang=zh) | 把 TinyGPU v2 一个模块一个模块地拆开 | 引脚预算、内存布局、总线分时、定点数、边函数、每一处取舍；可交互的总线时间图和光栅化演示 |
| [2 · 从零手写仿真器](https://bricelucifer.github.io/gpu-lab/emulator.html?lang=zh) | 6 步自己写出仿真器 | 约 300 行 C++、一个真实的 QSPI 时序 bug、每步都有可验证的检查点 |
| [3 · 改造与优化](https://bricelucifer.github.io/gpu-lab/optimize.html?lang=zh) | 改 Verilog | 三角形上限 1023 → 2047、可编程调色板、提速 1.5–2.4 倍且每帧逐像素不变、一个游戏和一张 3D 地图 |
| [4 · 设计自己的 GPU](https://bricelucifer.github.io/gpu-lab/fpga-gpu.html?lang=zh) | 从零设计 FPGA 级 GPU | 片内双口显存、每时钟 4 像素、Gouraud 光照；3968 个三角形的地球，50 MHz 下约 925 帧/秒 |
| [5 · NES 游戏芯片](https://bricelucifer.github.io/gpu-lab/nes.html?lang=zh) | 没有帧缓冲的 GPU | Verilog PPU + 周期精确的 C++ 6502（nestest 8991 行全部一致），能玩免费自制游戏 |
| [6 · 延伸阅读与练习](https://bricelucifer.github.io/gpu-lab/learn.html?lang=zh) | 继续走 | 书单、学习顺序、11 道由易到难的练习、速查表 |

## 快速开始（macOS）

```sh
brew install verilator sdl2 uv
make          # 编译全部仿真器
make test     # 下载测试 ROM，跑全部检查
```

运行：

```sh
cd tinygpu-v2/verilator_sim && ./obj_dir/tinygpu_v2 ../3Dmodels/globe_1368_bluemarble.bin   # TinyGPU 地球
cd tinygpu-v2/verilator_sim && ./obj_dir/tinygpu_v2 -game                                  # 3D 躲避游戏
cd tinygpu-v2/verilator_sim && ./obj_dir/tinygpu_v2 -map                                   # 3D 地形图
cd nes && ./obj_dir/nes roms/homebrew/thwaite.nes                                          # NES 游戏
cd fpga-gpu && ./obj_dir/fpga_gpu                                                          # FPGA 级 GPU
```

各目录的 README 里有按键说明和全部命令行参数。Linux 上用发行版的 `verilator`（5.x）、`libsdl2-dev`
和 `uv` 也可以，但没有测试过。

## 测试

`make test` 会编译全部项目，下载 ROM（`scripts/fetch_roms.sh`，带 SHA-256 校验），然后跑
[`tests/run_tests.sh`](tests/run_tests.sh)：

- 精确数字：TinyGPU 读闪存的次数（10913 = 1 + 992 × 11）、教程第 1 步的扫描行数、nestest 的 8991 行日志、FPGA GPU 的三角形统计
- 教程第 6 步的画面必须和完整版仿真器**逐字节相同**
- 其余画面和 [`tests/golden.txt`](tests/golden.txt) 里记录的 SHA-256 比对
- 教程网页必须和它的源文件、引用的代码一致

画面哈希是在 macOS arm64 上记录的。硬件仿真是整数精确的，但 FPGA GPU 和几个演示的主机端用了浮点，
换编译器或 CPU 后画面可能有细微差别。确认改动正确后，可以用 `make golden` 重新记录。

## 目录结构

```
linear-gpu-lab/
├── tinygpu-v2/        TinyGPU v2（上游 + 标了 MOD 的改动，见 MODIFICATIONS.md）
│   ├── src/           Verilog
│   ├── verilator_sim/ 仿真器、游戏和地图演示
│   ├── OBJconverter/  模型转换、调色板工具、地球生成器
│   └── 3Dmodels/      模型文件（闪存镜像）
├── guide/             教程网站：src/（源文件）、build.py、assets/、img/、steps/（教程每一步的代码）
├── fpga-gpu/          rtl/ sim/ tools/ assets/
├── nes/               cpu/ ppu/ sim/ tests/（roms/ 由脚本下载）
├── scripts/           fetch_roms.sh
├── tests/             run_tests.sh, golden.txt
├── Makefile
├── LICENSE            Apache-2.0
└── NOTICE             第三方作品和许可证
```

教程网站是生成的：改 `guide/src/*.html`，然后 `make site`（只用 Python 3 标准库）。网页上的代码片段在生成时
直接从仓库读取，不会过时。`uv run guide/tools/make_images.py` 会用仿真器重新生成所有截图。

## 状态和限制

- 所有结果都来自 Verilator 仿真，还没有在 FPGA 上综合或上板。FPGA GPU 的 50 MHz 是设计目标，不是实测值。
- TinyGPU v2：模型只要有部分移出屏幕，芯片就会卡死（上游的已知限制，教程里解释了原因）。
- NES：只支持 0 号映射器（NROM），还没有声音。

## 许可证

本仓库自己的代码和文档使用 [Apache-2.0](LICENSE)。TinyGPU v2 来自 Matt Pongsagon Vichitvejpaisal
（Apache-2.0），其中个别文件有自己的许可证（`slowmpy.v` 是 GPL-3.0，`div.v` 是 MIT），详见 [NOTICE](NOTICE)。
NASA Blue Marble 图像属于公有领域。仓库里不包含任何游戏 ROM。

## 致谢

- Matt Pongsagon Vichitvejpaisal：TinyGPU v1 / v2 / v3
- Will Green（Project F）、Dan Gisselquist（ZipCPU）、Michael Bell、Pat Deegan：TinyGPU 用到的模块
- Kevin Horton：nestest；Damian Yerrick：Thwaite、Concentration Room
- NASA Goddard Space Flight Center：Blue Marble
- NESdev Wiki 社区：PPU 和 CPU 文档
