# linear-gpu-lab

从一颗真实流片的极简 GPU 出发，用 Verilator 在电脑上把它跑起来、读懂它、改造它，最后自己设计 GPU 和游戏芯片。所有硬件都是 Verilog，所有外围（CPU、内存芯片、显示器、手柄）都用 C++ 模拟。

> **English summary.** A hands-on GPU hardware lab. It runs Matt Pongsagon's TinyGPU v2 (a Tiny Tapeout
> ASIC) in Verilator with C++ models of its QSPI memories, VGA and gamepad, adds hardware mods
> (2047 triangles, programmable palette, 1.5–2.4x faster pipeline, verified pixel-identical), includes a
> step-by-step guide (Chinese) to rebuild the emulator, an NES-compatible PPU in Verilog with a C++ 6502
> that plays free homebrew games, and a new FPGA-class GPU (1 → 4 pixels per clock, about 925 fps for a
> 3968-triangle textured Earth at 50 MHz). Simulation only; nothing has been run on an FPGA yet.
> `make test` builds everything and checks it against recorded results.

## 里面有什么

| 目录 | 内容 | 亮点 |
|---|---|---|
| [`tinygpu-v2/`](tinygpu-v2/) | [TinyGPU v2](https://github.com/pongsagon/tt_um_pongsagon_tinygpu_v2)（Tiny Tapeout 芯片）+ 我们的仿真器和硬件改造 | 三角形上限 1023 → 2047；可编程 16 色调色板；渲染管线提速（茶壶 9.5 → 15 帧/秒，纹理地球 4.1 → 10 帧/秒），画面逐像素不变。改动见 [MODIFICATIONS.md](tinygpu-v2/MODIFICATIONS.md) |
| [`guide/`](guide/) | 教程网页：从零手写 TinyGPU v2 仿真器，6 步，每步都能编译运行 | [在线阅读](https://bricelucifer.github.io/gpu-lab/)，或用浏览器打开 `guide/index.html`；含 GPU 原理、性能优化过程、推荐书单 |
| [`nes/`](nes/) | NES 兼容游戏芯片：C++ 6502 + Verilog PPU | CPU 通过 nestest（8991 条指令，周期精确）；能玩 Thwaite、Concentration Room 等免费自制游戏 |
| [`fpga-gpu/`](fpga-gpu/) | 自己设计的 FPGA 级 GPU | 片内双端口显存、每周期 4 像素、65536 色、Gouraud 光照；3968 个三角形的地球，50 MHz 下约 925 帧/秒 |

TinyGPU v2 上还有两个演示：`-game`（3D 躲避小游戏）和 `-map`（可以用方向键平移的 3D 地形图）。

## 快速开始（macOS）

```sh
brew install verilator sdl2 uv
make          # 编译全部仿真器
make test     # 下载测试 ROM，跑全部检查
```

运行：

```sh
cd tinygpu-v2/verilator_sim && ./obj_dir/tinygpu_v2 ../3Dmodels/globe_1368_bluemarble.bin   # TinyGPU 地球
cd tinygpu-v2/verilator_sim && ./obj_dir/tinygpu_v2 -map                                   # 3D 地形图
cd nes && ./obj_dir/nes roms/homebrew/thwaite.nes                                          # NES 游戏
cd fpga-gpu && ./obj_dir/fpga_gpu                                                          # FPGA 级 GPU
```

各目录的 README 里有按键说明和全部命令行参数。Linux 上用发行版的 `verilator`（5.x）、`libsdl2-dev` 和 `uv` 也可以，但没有测试过。

## 测试

`make test` 会编译全部项目，下载 ROM（`scripts/fetch_roms.sh`，带 SHA-256 校验），然后跑 [`tests/run_tests.sh`](tests/run_tests.sh)：

- 精确检查：TinyGPU 读闪存的次数（10913 = 1 + 992 × 11）、教程第 1 步的扫描行数、nestest 8991 行日志、FPGA GPU 的三角形统计
- 教程第 6 步的画面必须和完整版仿真器**完全一样**
- 其余画面和 [`tests/golden.txt`](tests/golden.txt) 里记录的 SHA-256 比对

画面哈希是在 macOS arm64 上记录的。硬件仿真是整数精确的，但 FPGA GPU 和几个演示的主机端用了浮点运算，换编译器或 CPU 后画面可能有细微差别。确认改动正确后，可以用 `make golden` 重新记录。

## 目录结构

```
linear-gpu-lab/
├── tinygpu-v2/        TinyGPU v2（上游 + 改动）
│   ├── src/           Verilog（MOD 标出改动）
│   ├── verilator_sim/ 仿真器、游戏和地图演示
│   ├── OBJconverter/  模型转换、调色板工具、地球生成器
│   └── 3Dmodels/      模型文件（闪存镜像）
├── guide/             教程网页 + steps/step1–6.cpp
├── nes/               cpu/ ppu/ sim/ tests/（roms/ 由脚本下载）
├── fpga-gpu/          rtl/ sim/ tools/ assets/
├── scripts/           fetch_roms.sh
├── tests/             run_tests.sh, golden.txt
├── Makefile
├── LICENSE            Apache-2.0
└── NOTICE             第三方作品和许可证
```

## 状态和限制

- 所有结果都来自 Verilator 仿真，还没有在 FPGA 上综合或上板。FPGA GPU 的 50 MHz 是设计目标，不是实测值。
- NES：只支持 0 号映射器（NROM），还没有声音。
- TinyGPU v2：模型只要有部分移出屏幕，芯片就会卡死（上游的已知限制）。

## 许可证

本仓库自己的代码和文档使用 [Apache-2.0](LICENSE)。TinyGPU v2 来自 Matt Pongsagon Vichitvejpaisal（Apache-2.0），其中个别文件有自己的许可证（例如 `slowmpy.v` 是 GPL-3.0，`div.v` 是 MIT），详见 [NOTICE](NOTICE)。NASA Blue Marble 图像属于公有领域。仓库里不包含任何游戏 ROM。

## 致谢

- Matt Pongsagon Vichitvejpaisal：TinyGPU v1 / v2 / v3
- Will Green（Project F）、Dan Gisselquist（ZipCPU）、Michael Bell、Pat Deegan：TinyGPU 用到的模块
- Kevin Horton：nestest；Damian Yerrick：Thwaite、Concentration Room
- NASA Goddard Space Flight Center：Blue Marble
- NESdev Wiki 社区：PPU 和 CPU 文档
