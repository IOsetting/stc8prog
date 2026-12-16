#  stc8prog - STC ISP 烧录工具

stc8prog 是一个用于STC 8051系列微控制器的命令行烧录工具, 
用于解决在Linux下烧录 STC8H/STC8G/STC8A8K64D4 系列芯片的问题. 
当前只支持 STC8H/STC8G/STC8A, STC15 (FWVER > 0x72) 系列型号. 

STC微控制器有一个基于UART/USB的引导装入程序(BSL), 它在串口上利用基于包的协议来烧录代码储存器和IAP储存器,
这被称为在线系统编程(ISP). 这个工具是依据STC8H数据手册中ISP描述而制作的.

### 已测试通过的型号:

* STC8A8K64S4A12
* STC8A8K64D4
* STC8G1K08A
* STC8H1K08
* STC8H3K32S2
* STC8H3K64S4
* STC8H8K64U
* STC15W104
* STC15F104W
* STC15W408AS
* STC15F2K60S2

# 使用

## 命令行工具

烧录时需要对MCU重新加电, 过程和stcgal, 以及官方的stc-isp工具是一样的.

```
Usage: stc8prog [options]...
  -h, --help                    display this message
  -p, --port <device>           set device path
  -s, --speed <baud>            set download baudrate
  -r, --reset <msec>            make reset sequence by pulling low dtr
  -r, --reset <cmd> [args] ;    command to perform reset or power cycle
  -f, --flash <file>            flash chip with data from hex file
  -e, --erase                   erase the entire chip
  -i, --info                    detect chip, display full info and exit
      --irc-mode <mode>         set IRC mode: last, preset, trim
      --irc-freq <freq>         target IRC frequency (e.g. 24000000, 24M, 11.0592M)
  -t, --trim-tol <pct>          max dynamic trim error percent (default: 1.0)
  -d, --debug                   enable debug output
  -v, --version                 display version information

Baudrate options: 
   4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 500000, 576000,
   921600, 1000000, 1152000, 1500000, 2000000, 2500000, 3000000, 3500000,
   4000000
```

### 读取芯片信息

在 2400 波特率下握手检测 MCU，打印握手包中的所有解析信息（芯片型号、固件版本、ISP-IRC 频率、当前 IRC 校准参数、唤醒定时器频率、硬件选项字节、出厂预设 IRTRIM 表以及原始握手包数据），随后直接退出，不修改 Flash 和芯片选项。
```bash
./stc8prog -p /dev/ttyUSB0 -i
```

### 检查

与MCU作握手通信, 过程不作任何写入. 过程中先通过2400波特率握手, 再切换到115200波特率握手
```bash
# 2400 baud -> 115200 baud
./stc8prog -p /dev/ttyUSB0
```
可以使用参数`-s`指定其它的波特率(必须在可选的波特率列表里)
```bash
# 2400 baud -> 1152000 baud
./stc8prog -p /dev/ttyUSB0 -s 1152000
```

### 擦除
擦除整块MCU
```bash
./stc8prog -p /dev/ttyUSB0 -e
```

### 烧录
建议在烧录时带上擦除参数
```bash
./stc8prog -p /dev/ttyUSB0 -e -f foo.hex
```
使用更高的波特率可以加速烧录
```bash
./stc8prog -p /dev/ttyUSB0 -s 1152000 -e -f foo.hex
```

### 设置 IRC 模式与频率

通过 `--irc-mode` 支持三种 IRC 模式：

* `last`：沿用芯片上次调节并保存的 IRC 频率与参数
* `preset`：使用芯片出厂预校准的 IRTRIM 表（适用于 Bootloader >= 7.3.12 的 STC8G/8H、STC8A/8F），必要时自动选择整数分频系数 `CLKDIV`
* `trim`：下载前在线动态测频并微调内部 RC 振荡器到目标频率（支持 STC8G/8H、STC8A/8F、STC15B 和 STC15）

`--irc-freq` 支持直接指定 Hz 或带 `K`/`M` 单位（例如 `24000000`、`24M`、`11.0592M`）。可通过 `-t` / `--trim-tol` 指定动态调频允许的最大误差百分比（默认 `1.0`）。

```bash
# 烧录并使用芯片出厂预设频率（如 24MHz 或 11.0592MHz）
./stc8prog -p /dev/ttyUSB0 -e -f foo.hex --irc-mode preset --irc-freq 24M
./stc8prog -p /dev/ttyUSB0 -e -f foo.hex --irc-mode preset --irc-freq 11.0592M

# 烧录并在线动态调节 IRC 到目标频率（最大误差容差 0.5%）
./stc8prog -p /dev/ttyUSB0 -e -f foo.hex --irc-mode trim --irc-freq 22.1184M -t 0.5

# 烧录并沿用上次调节的 IRC 频率
./stc8prog -p /dev/ttyUSB0 -e -f foo.hex --irc-mode last
```

## 集成到PlatformIO

### 1. 添加到 packages 

PlatformIO的packages目录默认路径是 `/home/[username]/.platformio/packages`
1. 在下面新建一个目录 tool-stc8prog
1. 将可执行文件 stc8prog 复制到这个目录下

### 2. Configurate platformio.ini

在项目的platformio.ini中新建一个env, 可以用现有的env复制创建, 修改`upload_protocol`选项为`custom`, 并增加对应的配置参数, 下面是一个例子
```
[env:stc8h3k32s2-stc8prog]
platform = intel_mcs51
board = stc8h3k32s2
upload_protocol = custom
upload_port = /dev/ttyUSB0
upload_flags =
    -p
    $UPLOAD_PORT
    -s
    1152000
    -e
upload_command = ${platformio.packages_dir}/tool-stc8prog/stc8prog $UPLOAD_FLAGS -f $SOURCE
```
如果需要通过拉低DTR来复位MCU, 在 `upload_flags` 中添加`-r 5`  
如果需要把这个env设置为默认, 把它修改为 `default_envs`
```
[platformio]
default_envs = stc8h3k32s2-stc8prog
```
更多说明和配置项请参考文档 [platformio section_env_upload](https://docs.platformio.org/en/latest/projectconf/section_env_upload.html)

### 3. 烧录

通过菜单或快捷键 `Ctrl`+`Alt`+`U` 开始烧录, 如果过程中出现错误, 需要看到更多的日志信息, 可以通过verbose方式

1. 点击左侧导航栏中PlatformIO的图标
1. 在`PROJECT TASKS`中, 点击展开`[your env name]`
1. 在里面点击展开 `Advanced`
1. 点击 `Verbose Upload`, 这样会输出完整的命令行信息


# 从源码构建

安装 DEV-tools  
```shell
sudo apt install build-essential
```
检出项目
```shell
# GitHub
git clone https://github.com/IOsetting/stc8prog.git
# Gitee
git clone https://gitee.com/iosetting/stc8prog.git
```
编译
```shell
cd stc8prog
make
```
(可选)安装到系统
```shell
sudo make install
```

# Gentoo linux

dev-embedded/stc8prog-9999 安装包位于 unoficial rasdark overlay. 二进制文件来源于 https://github.com/IOsetting/stc8prog.git 的最新提交

# Windows: 使用 Cygwin 编译

1. 安装 Cygwin
2. 安装 'gcc-core' 和 'make'
3. 使用命令行, 导出最新的 stc8prog 源代码
4. 运行 Cygwin 命令行
5. 导航至 stc8prog 源代码目录 (windows disks are mapped to /cygdrive; eg. to navigate to 'stc8prog' folder located on 'D' drive, use 'cd /cygdrive/d/stc8prog/')
6. 运行`make`进行编译

* 默认设置下, Cygwin 的 gcc binary 需要 cygwin1.dll 才能正常工作, 可以从 Cygwin 的安装目录复制.