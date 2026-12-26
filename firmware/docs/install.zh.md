# 在电台上安装 ShackBox

[English](install.md)

> 本页是英文版 [install.md](install.md) 的中文译文。**以英文版为准**：两者
> 不一致时，请按英文版操作。

ShackBox 是 va3bpf 的 [Open705](https://github.com/va3bpf/Open705)（MIT 许可）
的分支：从 SD 卡启动、钩子、DSP 程序和驱动都是 Open705 的成果。本页的
“Open705”指这个上游项目（它的测试 FPGA、它的说明）；你安装的固件是 ShackBox。

动手之前请先通读全文。安装的风险由你自己承担。

## 电台上会改动什么

只改 **bootstrap**，也就是电台主 flash 最前面的 64 KiB。钩子（`hook/`）
就放在这里，由电台自带的固件升级功能装进去，随一个打过补丁的官方固件包
一起写入。其余一概不动：

- 原厂固件仍留在 flash 里，开机时按住 POWER，或者卡槽里没有带 `BOOT.BIN`
  的卡，就照常启动原厂固件；
- ShackBox 的程序（`BOOT.BIN`、`APP.BIN`、`DSPPROG.BIN`、`FPGA.BIN`）
  只放在 SD 卡上；
- ShackBox 从不写电台的 flash 和 EEPROM。它只读 EEPROM，自己的设置存在卡上的
  `\IC-705\SETTINGS.BIN`。

真正有风险的是安装这一步。升级程序要重写 bootstrap，而 bootstrap 一旦损坏，
电台自己没有任何办法恢复。写入时断电，或者钩子在交出控制权之前出错，电台就
完全开不了机，只能拆机用 flash 编程器修复（见“电台完全开不了机”）。所以第一步
必须先备份。

## 1. 备份电台

装任何东西之前先备份。这些是电台自己的数据，有些在别处根本找不到：

| 内容 | 芯片 | 为什么要 |
|---|---|---|
| 主 flash，16 MiB（`IC704_ARM.bin`） | IS25LP128 | bootstrap 和固件：电台开不了机时，用编程器写回去的就是它 |
| EEPROM，2 × 128 KiB（`IC705_EEPROM.bin`、`IC706_EEPROM.bin`） | I²C EEPROM | 这台电台的校准数据（射频、触摸屏）和设置。任何 Icom 固件包里都没有 |
| DSP/FPGA flash，2 MiB（`IC553_DSP_FPGA.bin`） | IS25LP016D | 完整起见 |
| WLAN flash，4 MiB（`WLAN_FLASH.bin`） | Macronix SPI NOR | 完整起见；可能含 Wi-Fi 设置和 MAC 地址 |

用 [ic705-backup-firmware](https://github.com/Curium-3391/ic705-backup-firmware)
做备份：它把你的官方固件包改成一个备份固件，把五个芯片全部读到 SD 卡上，
读两遍，用 SHA-256 核对两遍是否一致，不写任何东西。写这份文档时它支持
`705J140.dat`（日版电台）；出口版（`705E140.dat`）需要先移植到该版本的地址。
按它的 README 操作，用它的 `tools/verify_b5_backup.py` 检查备份文件，然后重新
装回你的官方固件包。

另外再用原厂方式存一份设置：SET > SD Card > Save Setting。

ShackBox 运行以后，`APP.BIN` 还会自动把两颗 EEPROM 复制到卡上（`EEPR705.BIN`、
`EEPR706.BIN`；见 `docs/card.md` 的 The EEPROM backup）。这是第二份副本，不能
代替上面的备份。

备份不要只留在卡上，至少存两个地方。备份属于隐私：EEPROM 里是这台电台的
校准数据，WLAN flash 里可能有网络设置。不要公开。

## 2. 制作打过补丁的固件包 705SDB40.dat

**省事的做法：** 把 `705E140.dat` 放进 `firmware/`（见下面第 2 点），运行
`python3 build.py`（见 `README.md` 的“编译”）。它会完成这一步和下一步，编译器也
自动下载，卡上要用的文件全部放在 `build/card/IC-705/`。下面是它具体做了什么。

本仓库不含任何 Icom 固件。电台要安装的固件包，由你在自己的电脑上，用 Icom 的
官方固件包自己做出来。

需要 Linux、macOS 或 Windows 上的 WSL，装好 `arm-none-eabi-gcc`
（Debian、Ubuntu：`sudo apt install gcc-arm-none-eabi`）和 `python3`。
别的都不用：`decoder/` 里的解码器只用 Python 标准库。

1. 从 Icom 官网下载 IC-705 的官方固件，从下载包里取出 `705E140.dat`。
   `E` 是出口版（美国、欧洲等），`J` 是日版；必须和你电台正在跑的版本一致
   （SET > Others > Information > Version）。
2. 把它放到本仓库顶层的 `firmware/` 里。Git 忽略这个目录，所以它不会被提交：

   ```
   firmware/705E140.dat
   ```

3. 编译钩子并生成固件包：

   ```sh
   sh hook/build.sh firmware/705E140.dat
   ```

   这会编译钩子（`hook/hook.bin`，约 8 KB），并写出 `hook/705SDB40.dat`，
   大小和官方固件包相同。最后会打印一行，类似：

   ```
   705SDB40.dat: hook 8476 bytes, md5 45b0eccb..., sha256 f656f60a...
   ```

   （`SDB` 取 “SD boot”，`40` 表示它是从 1.40 固件做出来的。用
   `705E141.dat`（1.41 版）做出来的包也叫这个名字。）

`build.sh` 调用的 `hook/make_dat.py` 会对你的固件包做这些事：

- 先核对固件包自带的 MD5，损坏的包直接拒绝；
- 解码固件包，核对其中的 bootstrap 是否与 1.40/1.41 的原厂 bootstrap 完全
  一致（按 MD5）。其他任何 bootstrap，比如已经打过补丁的包，一律拒绝；
- 在 bootstrap 里改三处，把钩子放进 `0x5000` 处的空闲区域。固件本体、
  DSP/FPGA 映像和包里其余部分都不动；
- 重新编码固件包并写入新的 MD5，然后再把结果解码一遍，核对里面的 bootstrap
  就是它要写的那个。

如果它报错停下，就不会写出任何固件包：这时什么都不要装。目前只用
`705E140.dat` 在真机上这样装过。`705E141.dat`（1.41，Icom 官网现在提供的版本）
**尚未测试**：只在电脑上检查过，还没有在电台上装过钩子。它的 bootstrap 是原厂的，
FPGA、DSP 和 WLAN 部分与 1.40 相同（只有 Icom 的主程序不同），`make_dat.py`
也能做出并核对它的 `705SDB40.dat`。`shackbox-setup` 只有加 `--untested` 才接受它。

## 3. 编译卡上的程序

见 `README.md` 的“编译”。最后得到：

| 文件 | 来源 |
|---|---|
| `BOOT.BIN` | `src/build/BOOT.BIN` |
| `APP.BIN` | `src/build/app/APP.BIN` |
| `DSPPROG.BIN` | `src/build/dsp/DSPPROG.BIN` |
| `FPGATEST.BIN` | 电台加载的 FPGA，默认使用：ShackBox 的 “fixed2”，即 VA3BPF 的 Open705 FPGA 设计（MIT）加上 ShackBox 的修改，SHA-256 `32ef302512a9a48f152bff6956151a8b2de36223ab05cf54f911d240a879a13a`；源码在 `fpga-fixed2` 分支。ShackBox 改了 `rtl/sport_in.sv`（每个发射 I 样本与同一帧的 Q 配对）和 `rtl/tx.sv`（CIC 只在未发射时重新对齐和清零）。反向边带的修正已在仿真中检查，台架测量待做 |
| `FPGA/VA3BPF.BIN` | 可选的备用文件，用于对比测试：VA3BPF 的原版，[Open705 v0.3.0](https://github.com/va3bpf/Open705/releases/tag/v0.3.0) 的 `FPGATEST.BIN`（0.4.0 到 0.6.0 相同），SHA-256 `64aeef0a5acb592c26932a5cd38c5859d08ac113ad4afdc9a50e7f5200005f65`。电台不会从 `FPGA\` 加载它：要测试它，把它复制为 `\IC-705\FPGATEST.BIN` 并重启（或 `python3 tools/ic705_update.py IC-705/FPGA/VA3BPF.BIN=FPGATEST.BIN --restart`）；用同样的方法把 fixed2 复制回去 |
| `FPGA.BIN` | 可选：原厂 FPGA，从你的官方固件包取出，见下文 |

### FPGA.BIN（可选）

ShackBox 默认用 Open705 的 FPGA（`FPGATEST.BIN`）启动。选择 SET > Function > FPGA:
Stock，或 `FPGATEST.BIN` 不在卡上、无法启动时，改用原厂 FPGA（屏幕和日志会说明）：
卡上有 `FPGA.BIN` 就用它，没有就用电台自身 DSP/FPGA flash 里的那份。所以不再需要
`FPGA.BIN`。如果仍想放到卡上，它不在本仓库里，要从同一个官方固件包里取出来：

```sh
python3 decoder/ic705_decode.py firmware/705E140.dat /tmp/dec
python3 tools/dsp_split.py /tmp/dec/dsp.image.bin /tmp/card
```

1. `ic705_decode.py` 把整个固件包解码到 `/tmp/dec`。其中的 `dsp.image.bin`
   有 2 MiB，就是升级程序写进电台 DSP/FPGA flash（IC553）的映像。
2. `dsp_split.py` 从这个映像里切出两个程序，并打印：

   ```
   DSPPROG.BIN  tag 30601120, 144348 bytes
   FPGA.BIN     tag 30001010, 348812 bytes
   ```

   （这是 `705E140.dat` 的数字。）

只把 `/tmp/card/FPGA.BIN` 拷到卡上。旁边那个 `DSPPROG.BIN` 是 Icom 自己的
SHARC 程序，不是 ShackBox 的：卡上要用 `src/build/dsp/DSPPROG.BIN`。

第 1 步备份出来的 `IC553_DSP_FPGA.bin` 是从电台上直接读出的同一个 2 MiB 映像，
`dsp_split.py` 也能用它。

这两个文件都是 Icom 的代码：不要放进仓库，也不要转给别人。`/tmp/dec` 用完
可以删掉。

## 4. 准备 SD 卡

在一张 FAT32 卡上放：

```
\IC-705\BOOT.BIN
\IC-705\APP.BIN
\IC-705\DSPPROG.BIN
\IC-705\FPGATEST.BIN              Open705 的 FPGA，默认使用
\IC-705\705SDB40.dat              打过补丁的固件包，放在升级程序找的位置
\IC-705\705E140.dat               官方固件包，用来装回原厂
```

## 5. 安装钩子

1. 电池充满，或者接稳定的直流电源。升级过程中不要碰电台。
2. MENU > SET > SD Card > Firmware Update，选 `705SDB40.dat`，确认。电台写入
   固件包，然后重启进入原厂固件。这次重启不会启动卡上的程序：钩子只在用
   POWER 开机时才启动它。
3. 彻底断电，再轻按 POWER（见下文）：ShackBox 从卡上启动。
4. 确认一次退路：关机，然后按住 POWER 约半秒开机：原厂固件启动。之后再彻底
   断电，轻按 POWER。
5. 把 ShackBox 第一次启动时做的 EEPROM 备份（`\IC-705\EEPR705.BIN`、
   `EEPR706.BIN`）从卡上拷出来。

### 彻底断电后开机进入 ShackBox

装好钩子之后、每次用读卡器更新之后，以及每当轻按 POWER 却进了原厂固件时，
都按这个做。

1. **关机。**
2. **拔掉 USB 线和直流电源。** 只要插着其中任何一根，原厂固件就不会彻底关机，
   下次开机就不经过钩子。
3. **轻按 POWER**（短按，不要按住）。ShackBox 启动：先是它的启动画面，然后是
   电台界面。
4. **如果进的还是原厂固件，就做一次冷启动：** 关机，取下电池约 30 秒（USB 和
   直流电源仍然拔掉），装回电池，再轻按 POWER。

**开机时按住 POWER 约半秒，启动的是原厂固件。** 这就是你的退路；原厂固件
从不会被删除。普通钩子不会让 POWER 灯显示任何东西；
[诊断版钩子](#诊断版钩子和它的灯码)会用闪灯告诉你为什么没有启动卡上的程序。

此后：

| 开机时 | 启动的是 |
|---|---|
| 短按，卡上有有效的 `BOOT.BIN` | ShackBox |
| 按住 POWER 0.5 秒 | 原厂固件 |
| 没有卡，或没有有效的 `BOOT.BIN` | 原厂固件 |

**用过原厂固件之后，注意线缆。** 如果上一次运行的是原厂固件，关机时插着
外接直流电源或 USB 线，那么下次开机即使短按，进的也还是原厂固件。原因是
有外部供电时原厂固件不会彻底关机，下次开机就不经过钩子。要进 ShackBox，
先拔掉直流电源和 USB 线这两根线，再关机、短按开机。

如果上一次运行的是 ShackBox，就不用管这些：它不管插没插线都会彻底关机，
下次短按照样进 ShackBox。

### 发射默认关闭

ShackBox 启动时发射是**关闭**的：全新安装之后如此，每次设置被重置之后（卡上
没有 `SETTINGS.BIN`，或者是旧版本存的）也是如此。关闭时，没有任何东西能让电台
发射：话筒或蓝牙耳机的 PTT、控制台的 `tx on`、FT8 和其他功能（WSPR、CW、RTTY、
APRS、BBS 和数字中继，以后加入的也一样）都不行。屏幕会显示 “transmit is off”，
控制台直接写寄存器和 DAC 的命令（`mw`、`dsp w`、`dsp dac`、`dsp f40`/`f24`、
`tx sub`、`tx subcmd`）也会被拒绝。

要发射，在电台上打开：**SET > Function > Transmit**，点一下这一行，让它显示 ON。
每次开机它都是关的（无论之前保存的是什么），要在电台上重新打开。Max TX Power
会保留。SWR 保护、心跳看门狗、频段规划、发射超时定时器，以及 docs/TX_WATCHDOG.md
里的其余保护照样有效。

旁边的 **SET > Function > Max TX Power** 是输出功率的上限，任何功能、控制台
命令和旋钮（包括 RF POWER）都不能超过它。新安装或设置复位后，它从 **100 %**
（满功率，电台的 10 W）起（Bruce 的决定，2026-12-24）；你之前设过的值会保留。
点一下这一行换一档（1、2、5、10、25、50、100 %）。台架上第一次测试时设成 1 %：
刚好够 SDR 收到信号、检查频偏和频谱。早期测试版把每次发射限制在 10 %；这个版本
不再这样。各频段的功率还没有校准（电台的 Po 表在低功率时读数偏高）。先接假负载
测试，SDR 要离远一点或者加衰减，以免前端过载。

测试期间（发布后的头几周）Transmit 默认保持关闭。

### 打开发射（风险自负）

> **请先读这一段。** ShackBox 是测试版固件，按原样提供，不附带任何担保
> （MIT 许可）。**发射的风险由你自己承担。** 你需要业余无线电执照，并遵守
> 你所在国家的频段和功率规定。你是控制操作员，要对自己的信号负责。这个版本
> 允许满功率（10 W）。各频段的功率还没有校准。在 Open705 的测试 FPGA 上，
> 谐波和杂散还没有与原厂对比过。

**上天线之前**

- 先接**假负载**，用最低功率发射：把 Max TX Power 设成 1 %（新安装时它从 100 % 起）。
- 用 SDR 或频谱仪看信号：频偏、带宽和杂散。SDR 要加衰减或离远一点，以免前端
  过载。
- 电台发射时，人不要离开。

**怎么打开**

1. MENU > SET > Function > **Transmit**：点一下这一行，让它显示 ON。
2. SET > Function > **PTT Lock** 每次开机都是 ON。要用话筒或蓝牙耳机的 PTT，
   点一下把它改成 OFF。
3. SET > Function > **Max TX Power** 新安装时从 100 %（满功率）起；你之前保存的
   值会保留。它是每个功能和 RF POWER 旋钮的上限。点一下这一行换一档：1、2、5、
   10、25、50、100 %，然后回到 1 %。
4. 在发布版自带的 Open705 FPGA 上（SET > Function > FPGA: Open705，默认，按
   SHA-256 识别）可直接发射。换成其他 `FPGATEST.BIN` 时，每次发射都会被拒绝，直到你在 SET > Function > **TX on Test FPGA** 允许（要确认一次）。
   每次开机都会重新拒绝。

全新安装或设置被重置之后（卡上没有 `SETTINGS.BIN`，或者是旧版本存的），
Transmit 会回到 OFF。这个版本里有些发射功能不管开关怎样都仍然锁着
（`docs/TX_WATCHDOG.md` 列出了每一条发射路径）。

**打开以后仍然在保护你的**

- **频段规划：** 在 IC-705 能用的业余频段以外，发射会被拒绝（SET > Function >
  TX Band Plan）。
- **SWR 保护：** 超过 3:1，本次发射剩下的时间里激励降到最低；超过 5:1，立即
  停止发射，并保持关闭，直到你松开 PTT，并在 SET > Function > TX Protection
  里清除。
- **功放保护**（Open705 的）：反射功率超过 1 W 时减小激励（超过 2 W 立即减半）；
  功放电流超过 2.6 A 时减小激励，超过 3.2 A 停止发射。
- **发射超时定时器：** 默认 3 分钟（SET > Function > Time-Out Timer 可设 1 到 30
  分钟）。
- **心跳：** 发射中如果电台的任务停住，约 0.4 秒内停止发射。
- **自动发射的功能**（FT8、CW 自动键、RTTY、网页上的 PTT）各有自己的限制：
  一次发射的时长、重试次数、每小时发射次数；电台 10 分钟没人操作就停下
  （`docs/TX_WATCHDOG.md`）。
- 发射被拒绝时，屏幕会说明原因，例如 “transmit is off (SET > Function)”、
  “PTT Lock is on”、“high SWR (latched)”、“outside the amateur band” 或
  “test FPGA, not allowed yet”。

**再关掉**

SET > Function > Transmit：点一下这一行，让它显示 OFF。发射中关掉，发射会
立即结束。再把 Max TX Power 换回 1 %。

如果发现任何不对（功率、杂散、意外的拒绝、停不下来的发射），先把 Transmit
关掉，再用 **Beta bug report** 表单报告：
<https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml>。

## 6. 更新 ShackBox

新版本只改卡上的文件；钩子和 `FPGA.BIN` 不变，电台的 flash 也不会再被改动。
先把卡上的 `\IC-705` 和 `\SHACKBOX` 两个文件夹拷到电脑上备份。

- **用读卡器：** 关机，取出卡，把 `BOOT.BIN`、`APP.BIN` 和 `DSPPROG.BIN`（还有
  发布包里的 `WORLD.MAP`）拷到 `\IC-705`，把卡插回去，然后
  [彻底断电后轻按 POWER](#彻底断电后开机进入-shackbox)。
- **通过 USB**，卡留在电台里，ShackBox 正在运行并插着 USB 线：工具把文件发过去，
  然后用新文件重启 ShackBox。

```sh
python3 tools/ic705_update.py BOOT.BIN APP.BIN DSPPROG.BIN --restart
```

（也可以先用 `--run` 启动工具，再插着 USB 线开机：这是 `BOOT.BIN` 的 remote
mode，见 `docs/card.md`。）通过 USB 或 Wi-Fi 更新后，电台会自己重启。如果之后
显示的是原厂固件，或者什么都没有，就
[彻底断电后轻按 POWER](#彻底断电后开机进入-shackbox)。

电台连上 Wi-Fi 之后（MENU > SET > WLAN Set，或在 USB 控制台输入 `wifi join
SSID 密码`），也可以不接线，通过网络更新：`--host` 填电台的名字 `ic705.local`
（mDNS；`WIFI.TXT` 里的 `NAME`），或 WLAN Set 页面上显示的地址，`--restart` 让新的
`APP.BIN` 立即启动。

```sh
python3 tools/ic705_update.py --host ic705.local src/build/app/APP.BIN --restart
```

加上 `--password` 和 `WIFI.TXT` 里的 `CONSOLE_PASSWORD`。这是必需的：没有设置时，7050 端口会拒绝连接，网页也会关闭，以免同一网络上的其他人看到或操作电台。

用浏览器打开 `http://ic705.local/`，就是电台自己的网页：按 IC-705 前面板排布，
有实时更新的屏幕（用鼠标点击、拖动即触摸，滚轮转主旋钮）、按键和旋钮（拖动或
滚轮旋转，单击按下）、接收音频（喇叭格栅里的 AUDIO），下方是控制台（先显示
日志，之后可像 USB 一样输入命令）。

在 `WIFI.TXT` 中设 `TCI=ON`（或在控制台输入 `wifi tci on`）后，支持 TCI 的软件可通过
`ws://ic705.local:40001/` 连接电台：读取和设置频率、模式，读取 S 表，接收音频。仅接收，
任何发射类命令都会被拒绝。TCI 没有密码，同一网络中的任何人都能调台和收听；在不信任的网络上请保持关闭。
在电脑上检查：

```sh
python3 tools/tci_rxcap.py --host ic705.local --seconds 10 rx.wav
```

## 恢复原厂

用 SET > SD Card > Firmware Update 安装官方固件包（`705E140.dat`，或 Icom 更新的
版本）。它会把原厂 bootstrap 写回去，钩子随之消失。以后装任何官方升级也是同样效果。

## 出了问题怎么办

| 现象 | 处理 |
|---|---|
| ShackBox 崩溃或卡死 | 它会自己回到 `BOOT.BIN` 的 remote mode，并显示原因。用 `--run` 发一个修好的 `APP.BIN`，或者按住 POWER 开机进原厂固件。见[从崩溃或卡死中恢复](#从崩溃或卡死中恢复) |
| ShackBox 关不了机 | 按住 POWER 1 秒；还不行就取下电池 |
| 卡插着，短按开机却进了原厂固件 | 上次运行的是原厂固件，关机时插着直流电源或 USB 线；或者电台自己重启过（比如更新之后）。[彻底断电后轻按 POWER](#彻底断电后开机进入-shackbox)；如果还是进原厂固件，就按那里的冷启动做（取下电池约 30 秒） |
| ShackBox 启动了，但现在想用原厂 | 按住 POWER 开机，或者把卡拔掉 |
| 原厂固件工作不正常 | 重新安装官方固件包 |
| 设置或校准不对 | ShackBox 不写 EEPROM。先用 SET > SD Card > Load Setting 载入你存的设置。校准数据只能用编程器把 `IC705_EEPROM.bin` 和 `IC706_EEPROM.bin` 写回两颗 EEPROM 芯片（尚未实际做过） |
| 电台完全开不了机：有卡没卡、按不按 POWER 都一样 | 见下文 |

### 从崩溃或卡死中恢复

**你可能看到的**

- 屏幕不动了，按键和 POWER 都没反应。
- ShackBox 的启动画面，上面写着停下的原因。大多数崩溃之后，ShackBox 会自己
  回到启动阶段（`BOOT.BIN`）并显示原因。把这个画面拍下来。
- Icom 自己的画面自己出现了。芯片重启（比如硬件看门狗，除非你打开过，否则它
  是关的）会启动 Icom 的固件，因为钩子只在用 POWER 开机时才启动 ShackBox。
- 卡死之后 ShackBox 起不来了：轻按 POWER 启动的是 Icom 的固件，或者什么都没有。
- 装了诊断版钩子时：一个灯码（[灯码](#诊断版钩子和它的灯码)）。

**怎么做**

1. **断开所有电源。** 拔掉 USB 线和直流电源，取下电池，等约 30 秒。（只有这样
   才能清掉电台“关机”时仍然通电的那部分。）
2. **装回电池，轻按 POWER。** ShackBox 启动。
3. **先保存证据，再做别的。** 插着 USB 线，把日志从卡上拷出来：

   ```sh
   python3 tools/ic705_update.py --get LOG.TXT
   python3 tools/ic705_update.py --get LOG1.TXT     # 还有 LOG2.TXT、LOG3.TXT（更早的部分），如果有的话
   ```

   ShackBox 运行时会把日志写到卡上；崩溃之后，它的启动阶段会先把内存里还没
   写出的部分存下来，所以日志里留着出事之前的经过。拔电池只会丢掉最后几秒。
   `get` 在 BOOT.BIN 的 remote mode 下也能用（[card.md](card.md) 的
   *The log for a bug report*）。如果工具连不上电台，就关机，取出卡，用读卡器
   拷出 `\IC-705\LOG.TXT`（以及 `LOG1.TXT` 到 `LOG3.TXT`）。
4. **如果 ShackBox 还是起不来：**
   - 开机时按住 POWER 约半秒：Icom 的固件启动。确认电台本身是好的。
   - 再彻底断电一次，然后取出卡，再用力插回去。
   - 把 `\IC-705\` 里的 `BOOT.BIN`、`APP.BIN` 和 `DSPPROG.BIN` 与发布包核对
     （`SHA256SUMS.txt`，或者再运行一次 `shackbox-setup`，它会重新读每个文件），
     或者从发布包重新拷一遍。
   - 装上诊断版钩子，读它的灯码（[灯码](#诊断版钩子和它的灯码)）。

**设置看起来被重置或不对**

ShackBox 在卡上存两份设置，`SETTINGS.BIN` 和 `SETTINGS.BAK`，轮流写入。启动时
两份都读，用较新的那份好的；两份都坏，就用默认值启动（Transmit 关闭，Max TX
Power 100 %）。改动后大约 5 秒保存一次，
SET > Function > Transmit 立即保存，所以崩溃或拔电池只会丢掉最后几秒的改动，不会
丢掉文件。只有两份都在、都好、都写着 ON 时，Transmit 启动时才是 ON；关掉它时两份
都会写成 OFF。要恢复：

- **SET > SD Card > Load copy**，如果你用 **Save copy** 存过一份
  （`\IC-705\SETBAK.BIN`）。然后关机再开机。
- 或者在关机状态下，从你自己备份的卡里把 `SETTINGS.BIN` 和 `SETTINGS.BAK` 拷回
  `\IC-705\`。别的电台的这两份文件会带着它自己的 Transmit 状态（只拷一份则为 OFF）：第一次启动后请看一下
  SET > Function > Transmit。（用控制台的 `put` 传进去的文件总是 OFF。）

**报告问题**

用 **Beta bug report** 表单：
<https://github.com/bwattendorf/ShackBox/issues/new?template=beta-bug.yml>。
写清楚是哪个版本、你在做什么、看到了什么，再附上照片。**附上日志之前先看一遍，
删掉不想公开的内容：** 日志里可能有 IP 地址（Wi-Fi 网络名从不写进去：只有它的
第一个字母和长度），也可能有呼号、网格坐标或你不想公开的地点。序列号也要删掉。
**不要附上 `WIFI.TXT`、EEPROM 文件（`EEPR705.BIN`、`EEPR706.BIN` 及其带日期的
副本）或设置备份。**

**最后的办法：彻底回到原厂**

在 Icom 的固件下：MENU > SET > SD Card > Firmware Update，选你自己的 Icom 固件包
（`705E140.dat` 或 `705E141.dat`；`shackbox-setup` 在 `\IC-705\` 放了一份）
或更新的官方版本。它会把原厂 bootstrap 写回去，钩子随之消失。ShackBox 从没改过
你的校准数据和 Icom 的设置。第一次启动时做的 EEPROM 备份（`EEPR705.BIN`、
`EEPR706.BIN` 及带日期的副本）要妥善保管、不要公开：那是你这台电台自己的校准数据。

### 电台完全开不了机

bootstrap 坏了：安装被中断，或者钩子在启动任何东西之前就出错。这时没有任何
固件在运行，升级程序也用不了。

1. 拆开电台，在主板上找到主 flash：IS25LP128（SOIC-8）。
2. 用 SPI flash 编程器（3.3 V）把备份里的 `IC704_ARM.bin` 写进去。用测试夹
   在板上直接写时，可能需要让 CPU 保持在复位状态；否则就把芯片拆下来写。
3. 电台恢复到做备份时的样子。想回原厂的话，再装一次官方固件包。

JTAG，或者 RZ/A1H 的启动模式引脚，也是可行的途径。以上这些方法目前都还没有
在电台上用到或试过。

### 诊断版钩子和它的灯码

普通钩子（`705SDB40.dat`）不会让 POWER 灯显示任何东西。想知道为什么轻按 POWER
没有启动卡上的程序，就编译诊断版钩子（`DIAG=1 sh hook/build.sh
firmware/705E140.dat`，或 `shackbox-setup --diag`），用同样的方法安装
`705SDB4D.dat`。之后每次开机：

- **轻按 POWER：** POWER 灯亮约 3 秒，然后启动卡上的程序。如果启动不了，就改为
  闪出一个灯码（每个数字闪一组，整个灯码闪两遍），然后启动原厂固件。
- **两下短闪：** 这次重启不是用 POWER 开机（比如刚更新完）。启动的是原厂固件：
  [彻底断电后轻按 POWER](#彻底断电后开机进入-shackbox)。
- **按住 POWER 半秒：** 立即启动原厂固件，不闪灯。

灯码的含义见 `hook/README.md`。看完之后再装回 `705SDB40.dat`。
