# A7R4A FW 1.11 扩展菜单（A7R4-Addon 完整移植）

把 [Kailujiang/A7R4-Addon](https://github.com/Kailujiang/A7R4-Addon)（原目标 ILCE-7RM4 FW 1.20）完整移植到 **Sony ILCE-7RM4A（A7R IV A）FW 1.11** 的扩展菜单工具。

通过 USB Service Mode 把编译好的 addon 注入相机运行内存并 `dlopen`，**纯 RAM、不写 Flash、不改固件**。相机关机或断电后自动消失，下次使用重新注入即可。

> **适用范围**：仅针对 ILCE-7RM4A / 固件 1.11（build `39103_04.2025031501`）适配和实机验证。其他型号或固件版本请勿直接使用。
>
> **已知小问题**：Tab7 中的“试听当前快门音效”按钮当前无响应；通过真实快门触发自定义音效正常。详见 `DEVICE_ACCEPTANCE_20261223.md`。

## 功能概览

注入成功后，相机菜单最下面会出现第 7 个标签页“**拓展菜单**”，共 5 页：

- **第 1 页**：曝光补偿波轮屏蔽、水平仪/直方图同显、回放对焦位置、菜单触摸控制、快门音效模式与音量等；
- **第 2 页**：快门自定义音效选择/刷新、画幅遮罩与显示样式、恢复默认设置；
- **第 3–4 页**：LUT 选择、LUT 强度/对比度/饱和度、LUT 包扫描与加载、LUT 内核模块开关等；
- **第 5 页**：焦点包围（张数、步长、方向、开始/停止）。

默认注入 `host/toolkit/build/addon_a7r4a_stage2.so`（SHA-256 `21dc4e15e3cb6db760df2e18ce266aecd4bec1c81898fa1f2d7d117fcad303b0`）。

## 部署前准备

### 相机与线材

1. 相机电量建议 ≥ 40%，注入过程中保持开机并避免休眠。
2. 使用支持数据传输的 USB-C 线连接电脑，优先直连主板 USB 口。
3. 相机设置：`MENU → 设置 → USB 连接` 设为 **大容量存储（Mass Storage）**。
4. 关闭照片管理软件、手机助手等可能占用 USB 设备的程序。

### 电脑依赖

三端通用：

- Python 3.10+
- `pyusb`
- `pycryptodome`
- `keystone-engine`
- USB 底层需要 `libusb`（macOS 用 Homebrew 安装；Windows 用 `libusb-package`）

Windows 额外需要：

- `pywin32`
- `comtypes`
- `libusb-package`
- **Zadig**：用于把相机的 Mass Storage 接口切换到 WinUSB 或 libusb-win32 驱动（见下方 Windows 步骤）

### 获取仓库

```bash
git clone https://github.com/zhangjb029/A7R4A-FW111-A7R4-Addon.git
cd A7R4A-FW111-A7R4-Addon
```

建议将仓库放在没有空格或特殊字符的简单路径下。

## Windows 部署

### 1. 安装 Python 依赖

在 PowerShell 中运行：

```powershell
py -m pip install -r requirements.txt
```

如果没有 `py` 命令，可改用 `python -m pip ...`。Windows 所需的 `pywin32`、`comtypes`、`libusb-package` 已通过平台标记写入 `requirements.txt`。

### 2. 用 Zadig 替换相机驱动（关键步骤）

Windows 默认使用系统 U 盘驱动占用相机，无法发送 Service Mode 所需的 USB 控制请求，注入会失败。解决方式：

1. 相机设为 Mass Storage 并连接电脑，先在资源管理器确认能看到相机盘符；
2. 以管理员身份运行 [Zadig](https://zadig.akeo.ie/)；
3. 勾选 `Options → List All Devices`；
4. 下拉选择 Sony 相机对应设备（Mass Storage，Interface 0）；
5. Target driver 选择 **WinUSB**（也可选 libusb-win32），点击 **Replace Driver**；
6. 完成后资源管理器中相机盘符消失属于正常现象，说明设备已被 libusb 接管。

> 想恢复成普通 U 盘：打开设备管理器 → 找到该相机设备 → 右键“卸载设备” → 勾选“删除驱动软件” → 重新插拔。

### 3. 注入并查看日志

以**管理员身份**打开 PowerShell，在仓库根目录执行：

```powershell
py host\toolkit\tools\quick_push.py
```

脚本会自动完成：停止旧 addon（若存在）→ 上传 `addon_a7r4a_stage2.so` 到相机 `/tmp_bt` → 远程 `dlopen` → 打印过滤后的 addon 日志。

### Windows 常用命令

| 用途 | 命令 |
|---|---|
| 注入默认 addon | `py host\toolkit\tools\quick_push.py` |
| 只读取当前 addon 日志 | `py host\toolkit\tools\show_addon_log.py` |
| 只读探测相机型号（可选） | `py host\toolkit\tools\probe_camera.py --model-match ILCE-7RM4A --no-download` |
| 注入并录制终端原始输出（排查崩溃） | `py host\toolkit\tools\quick_push.py --capture` |

> 如果 `probe_camera.py` 报“读不到机身型号”，可加 `--force` 跳过型号校验；实际注入脚本默认已带强制参数。
>
> 直接调用底层脚本时请先 `cd host\toolkit`，然后执行例如：
> `py tools\inject_sd_loader.py --profile profiles\a7r4a_v111.json --force --loader build\addon_a7r4a_stage2.so`

## macOS 部署

### 1. 安装依赖

`host/a7r4a.sh` 会禁用用户级 site-packages，并优先使用仓库内的 `host/python/bin/python3`。因此推荐在仓库根目录创建一个虚拟环境：

```bash
python3 -m venv host/python
host/python/bin/python3 -m pip install -r requirements.txt
brew install libusb
```

请确保创建虚拟环境时使用的 `python3` 为 Python 3.10 或更高版本（`python3 --version` 可确认）。如果系统自带 Python 过旧，请先安装较新的 Python 3，再用它执行上面的 `venv` 命令。

### 2. 注入

在仓库根目录执行：

```bash
bash host/a7r4a.sh push
```

脚本会通过管理员权限执行（可能弹出密码框），实际调用 `host/toolkit/tools/quick_push.py`。如果系统自带 Python 版本不满足要求，可将 Python 3 指向已安装依赖的解释器后运行。

### macOS 常用命令

| 用途 | 命令 |
|---|---|
| 注入默认 addon | `bash host/a7r4a.sh push` |
| 仅查看 addon 日志 | `bash host/a7r4a.sh log` |
| 注入并抓崩溃现场输出 | `bash host/a7r4a.sh crash` |
| 只读探测相机 | `bash host/a7r4a.sh probe --model-match ILCE-7RM4A --no-download` |

## 成功标志

注入成功后，终端日志中应出现类似以下标记：

- `A7R4_SELFTEST_PASS`
- `A7R4_CHK_BAD=0x0`
- `SDK_TAB7_INSTALLED=1`
- `A7R4_FB_READY`

同时相机屏幕菜单最下方会出现“**拓展菜单**”标签页，能正常翻页和操作。

## 使用说明

### 快门音效

1. 在 SD 卡根目录创建 `SHUTTER_SFX\` 文件夹，放入 PCM WAV 文件（例如 `shutter_custom.wav`）；
2. 在 Tab7 中选择“刷新SD卡音效列表”，再选择自定义音效；
3. 按需设置快门音效启用方式（机械快门 / 电子快门 / 均启用）与音量（低 / 中 / 高）；
4. 实际按下快门验证播放（当前“试听当前快门音效”按钮无响应，属已知问题）。

### LUT

1. 在 SD 卡根目录创建 `LUT\`（或 `ZVC\`）文件夹，放入 `.zplook` 或 `.bin` LUT 文件；菜单最多扫描 65 条 LUT、16 个 LUT 包；
2. 注入后在 Tab7 进入 LUT 页面，打开“**LUT 内核模块**”开关（该开关默认关闭）；
3. 执行“刷新SD卡 LUT 列表”，再选择 LUT / LUT 包，并按需调节强度、对比度、饱和度等参数。

LUT 实时预览由 addon 内嵌的 `fl4.ko` 内核模块实现，无需额外复制内核模块到 SD 卡。确认 SD 卡中已有 LUT 文件后再打开 LUT 内核模块；若 LUT 列表为空，先检查文件扩展名与所在目录，再执行“刷新SD卡 LUT 列表”。

### 焦点包围

使用时相机需处于 **MF** 模式。进入 Tab7 第 5 页设置张数、步长和方向，选择开始并确认后，按 `MENU` 回到拍摄界面等待自动拍摄；可随时使用“停止焦点包围”。

### 退出与恢复

- 相机关机或断电后，RAM 中的注入内容全部消失；重新开机即为原始状态。
- 需要结束当前 addon 时，直接关闭相机电源即可。
- 注入不会写入 Flash 或固件分区。

## 常见问题

| 现象 | 处理方式 |
|---|---|
| 找不到 Sony 设备 | 确认 USB 线支持数据传输、相机处于 Mass Storage 模式、换 USB 口重试 |
| 报 Mass Storage 接口被系统驱动占用 | Windows 按上文用 Zadig 把接口驱动替换为 WinUSB / libusb-win32 |
| `No backend available` | Windows 安装 `libusb-package`；macOS 执行 `brew install libusb` |
| 缺少 `keystone` 或 `Crypto` 模块 | 重新执行对应平台的 `pip install` 命令，使用 64 位 Python |
| `probe_camera.py` 读不到机身型号 | 确认机型为 ILCE-7RM4A；可加 `--force` 跳过型号校验 |
| 注入过程中出现超时 | 相机串口内核日志可能占用输出；等待相机重启后重新连接并再次执行 `quick_push.py` |
| 注入后相机异常重启 | 关机重启后重新执行一次；需要排查时使用 `--capture` 抓取原始输出；重启会清空 `/tmp_bt` 中的旧日志 |
| LUT 菜单无反应或没有可选项 | 确认 `LUT\` 或 `ZVC\` 目录里已有 `.zplook` / `.bin` 文件，刷新列表，并打开 LUT 内核模块开关 |
| “试听当前快门音效”无声音 | 已知小问题：试听按钮当前不触发；请用真实快门验证自定义音效播放 |

## 目录结构

```text
README.md                         本部署说明
requirements.txt                  Python 依赖清单（含 Windows 平台依赖）
DEVICE_ACCEPTANCE_20261223.md     用户实机验收记录
REPORT.md                         静态移植分析、构建与验证报告
PUBLICATION_NOTES.md              发布脱敏说明
host/
  a7r4a.sh                        macOS 一键入口
  toolkit/
    tools/                        USB 注入、日志、探测等脚本
    profiles/a7r4a_v111.json      ILCE-7RM4A FW 1.11 偏移配置
    build/                        预编译 addon 与内核模块
    vendor/                       随仓库提供的第三方最小依赖
port/                             移植后的 addon 源码与构建产物
kmod/                             R4A FL4 内核模块源码与构建产物
tools/                            离线分析、构建与自断言脚本
evidence/                         偏移表、验证与验收证据
```

## 证据与限制

- **离线核验**：`tools/verify_full_port.py` 相关证据为 **183 PASS / 0 FAIL**，详见 `REPORT.md` 与 `evidence/verify_full_port.json`。
- **实机验收**：记录在 `DEVICE_ACCEPTANCE_20261223.md`，证据等级为用户实机反馈；不扩展为长期稳定性、其他固件/机型、SD loader、Flash 写入或升级路径验证。
- 本仓库只做纯 RAM 注入，不提供固件刷写方案；请自行备份并承担实机使用风险。

## 许可证与致谢

- 上游项目：[Kailujiang/A7R4-Addon](https://github.com/Kailujiang/A7R4-Addon)（MIT，许可证见 `LICENSE`）。
- USB Service Mode 协议参考：[ma1co/Sony-PMCA-RE](https://github.com/ma1co/Sony-PMCA-RE)（MIT）。
- 其他随仓库第三方组件的许可证见各自目录（例如 `host/toolkit/vendor/pmca/LICENSE-MIT.txt`）。

本仓库为对 ILCE-7RM4A FW 1.11 的适配移植版本，与 Sony 无关。
