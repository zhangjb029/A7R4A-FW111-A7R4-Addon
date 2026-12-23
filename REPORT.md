# A7R4A FW 1.11 完整移植 A7R4-Addon（rev2/main，2026-12-23）

> **后继实机反馈（2026-12-23，用户报告）**：本离线报告完成后，用户已在实机完成 USB Service Mode 纯 RAM 注入测试并报告**全部功能通过验收**；已知小问题为 Tab7 快门音效预听按钮无响应（实拍快门播放正常）。实机结果按用户反馈证据单独记录于 `DEVICE_ACCEPTANCE_20261223.md` / `evidence/user_acceptance_20261223.json`，不改变本报告的离线核验范围与未验证假设。

## 结论

上游 **Kailujiang/A7R4-Addon**（HEAD `714c626`，MIT，原目标 ILCE-7RM4 FW 1.20）已按用户要求**完整移植到 ILCE-7RM4A FW 1.11**（build `39103_04.2025031501`，FF01 备份 `ff01_backup_ILCE-7RM4A_1.11_20261207_130609`）：

- 原先的 **12 个 `FAIL_CLOSED` 定义全部消除**：6 个由 R4A 1.11 `av-cam.bin` 直接重定位（`FIX`），6 个 FB/PA 常量按证据限度继承 R4 基准（`CARRY_R4`）；`unresolved = []`。
- 生成源码树**无 `A7R4A_PORT` 编译卫兵、无空 blob/payload 桩、无模块禁用分支**（`guards = 0`，源码/二进制扫描标记均为 0）。
- 重新构建出 R4A 1.11 FL4 内核模块（`a7r4_fl4.ko`，20,520 B）、完整的 stage1/stage2 `.so`（分别 187,444 B / 711,268 B），内嵌重新构建的 KO 及双 HUD 载荷；宿主工具树 `host/` 使用新 profile、R4A `.so/.ko`，支持型号回退与 `remote` 探针。
- 自断言核验 `rev2/main/tools/verify_full_port.py`：**183 PASS / 0 FAIL，ok=True**。结果见 `rev2/main/evidence/verify_full_port.json` 与 `analysis/A7R4A_FW1.11_A7R4-Addon_full_port_verified_20261223.json`。

**本轮仍是纯离线静态分析 + 交叉编译验证：没有连接相机/USB，没有运行任何宿主工具脚本，没有注入、dlopen、刷写或设备写入。** 删除 fail-closed 后模块会实际尝试走功能路径，但未做任何实机行为验收；以下未验证项必须在实机前保留。

---

## 1. 输入与证据基线

| 项 | 值 |
|---|---|
| 上游源码 | `analysis/external_sources/a7r4-addon_20261223/`，HEAD `714c626`，只读未改 |
| 目标固件 | ILCE-7RM4A 1.11，`/version.txt` = `39103_04.2025031501` |
| 目标备份 | `sessions/ff01_backups/ff01_backup_ILCE-7RM4A_1.11_20261207_130609/`（`nflasha15.bin` 300 MiB ext2 等） |
| R4A 内核/应用镜像 | `analysis/a7r4a_extra_menu_v527_fw111_20261207/inputs/nflasha3/av-cam.bin`，17,561,044 B，SHA-256 `44e0c17bde9477fca8e2b3b6c2b0c93f309491a78134a4ec230dceeecb9c49fa`，`ORIL` 头，加载基址 `0x635c6000` |
| R4 基准（只读参照） | `analysis/a7rm4_v120/…` 的 `av-cam.bin`、`libObj.so`、`viewStlrec.uxc` 等（1.20 安装包解包） |
| R4A 库/rootfs | 工作区 `inputs/r4a_111/{usr,rootfs}`（只读副本，`evidence/inputs_111.json` 记录 SHA-256） |
| 工具链 | Zig 0.14.1 `analysis/a9_astra_port_20261120/toolchain/zig-x86_64-windows-0.14.1/zig.exe` |
| 证据层 | ①静态符号/重定位/段解析（最强）→ ②结构/token 相似度与指纹（依赖布局假设）→ ③R4 常量继承（`CARRY_R4`）→ ④交叉编译产物检查；**无实机层** |

`viewStlrec.uxc`：R4A `nflasha15` 备份 `/share/app/viewStlrec.uxc` 与 R4 1.20 版本**逐字节相同**（33,852 B，SHA-256 `a62041d8f252b40d0a1576be3947e160b145942f1ad3db2bc3571ff4f306b9c2`），因此上游双 HUD 载荷（2,730 字节）可原样复用，WID/资源 ID 全部保留。

---

## 2. 完整偏移解析与 fail-closed 消除

### 2.1 418 条定义

`rev2/main/evidence/offsets_addon_r4a_full.json`（SHA-256 `b8babf047df67b089438b6ea34c8c1329f283f2f9587843eacd36b423f13d88a`）：

| 判定 | 数量 |
|---|---:|
| `FIX` | 100 |
| `STRUCT_OK` | 72 |
| `CROSS_VERIFIED` | 2 |
| `CARRY_R4` | 6 |
| `CONST_KEEP` | 235 |
| `CROSS_CHECK_UNUSED` | 3 |
| 合计 | 418 |
| `unresolved` | 0 |

原 `FAIL_CLOSED 12` 的处置：

| 定义 | R4A 值 | 判定 | 依据摘要 |
|---|---:|---|---|
| `COORD_VA` | `0x63DEDAFC` | FIX | R4A `av-cam` 原始 12 B `23f506fa2846214600f0bdfb`；`bl 0x63b10f0c; mov r0,r5; mov r1,r4; bl 0x63dee282`；callee 与 R4 wrapper `0x63dd70e8` 对应函数结构一致 |
| `GRID_VA` | `0x63DF1654` | FIX | R4A 12 B 指纹 `38b50c46054650b101f19901` 精确匹配 |
| `PGAMMA_VA` | `0x63E1D36A` | FIX | R4A 14 B 指纹 `21464ff4c072c7f8240407f51f70`；`blx memcpy` 后继续点 `0x63e1d37c`（Thumb `0x63e1d37d`） |
| `GAMMA_SITE_VA` | `0x63E2AC4C` | FIX | 原字节 `0bf6a2ba` = `b.w 0x63c36194`（R4A 内层 `gamma_apply`） |
| `GAMMA_CAVE_VA` | `0x639C00D0` | FIX | `.text` 16 B 零间隙，前一条无条件 `b.w` 在 `0x639c00cc`，下一函数起始 `0x639c00e0` |
| `GAMMA_APPLY_R4` | `0x63C36195` | FIX | R4A 内层 `gamma_apply` `0x63c36194` 加 Thumb 位；入口 prologue 与 R4 `0x63c2328c` 一致 |
| `FB_UNIT_TYPE_FLIP` | `0x0004092E` | CARRY_R4 | R4A/R4 `libObj.so` 的 9×40 B 显示参数表逐字节相同（R4 `0x13b3d38` / R4A `0x13c5bd0`）；R4A 有 `dmm.ko`；运行时单元表未观察 |
| `FB_FALLBACK_FLIP_A` | `0x22A87000` | CARRY_R4 | R4 fallback 物理地址仅在 `/proc/udm/dmm_units` 动态解析不足 2 项时使用；未实机观察 |
| `FB_FALLBACK_FLIP_B` | `0x22B1D000` | CARRY_R4 | 同上 |
| `A7R3_PA_RENDER` | `0x202E0200` | CARRY_R4 | 旧 R3 头文件常量，编译模块未引用；随上游 R4 基准保留 |
| `A7R3_PA_FLIP_A` | `0x23A80000` | CARRY_R4 | 同上 |
| `A7R3_PA_FLIP_B` | `0x23B16000` | CARRY_R4 | 同上 |

`FB` 的主路径是运行时解析 `/proc/udm/dmm_units`；`CARRY_R4` 只说明静态证据不足，不证明 R4A 运行值等同。`libObj.so` 的 ioctl GOT 已按 R4A 重定位表解析为 `0x13B35D0`（`a7r4_fb.c` 与 `a7r4_fbprobe.c` 同步）。

### 2.2 内联自检表补齐（P3.1 同类问题已修）

旧 79 行内联表只覆盖每个 stage 自检表的 36/39 行，**漏掉了两个 stage 的 3 条 `SYSSND_*` 行**（模块同名宏已是 R4A 值，但自检表仍是 R4 旧字面量）。本次在派生脚本中补充 6 行并由生成器实际改写：

| 自检项 | R4A slot | R4A real |
|---|---:|---:|
| `SYSSND_STOP` | `0x0137d4d0` | `0x0030ee8d` |
| `SYSSND_RESUME` | `0x0137d4f0` | `0x0030ed71` |
| `SYSSND_SUSPEND` | `0x0137d4f4` | `0x0030ebc1` |

内联表现在共 **85 行**（stage1 39 + stage2 39 + native_tab7 7 行）；`verify_full_port.py` 新增断言确认两个 stage 不再出现旧 R4 字面量，并逐行匹配新 slot/real。当前生成端口源码的改写统计：`total 299 = defines 157 + inline 142 + extra 0 + guards 0`，`defines_unchanged 248`，`failures = 0`。

审计说明：`CROSS_CHECK_UNUSED` 的 3 个宏（`VU2_MENU_ROOT_OFF`/`VU2_PROC_MGR_GUARD`/`VU2_PROC_MGR_INST`）仅定义、从未引用，保留原值，不参与运行行为；其余仍出现旧 R4 地址的位置均为注释（kmod 注释等）或上述未用宏，不进入可执行代码。

---

## 3. 内核模块与运行载荷

### 3.1 R4A FL4 内核模块（`rev2/main/kmod/`）

- 由 `rev2/main/tools/build_kmod_r4a.py` 从上游 kmod 源码适配并编译：`rev2/main/kmod/build/a7r4_fl4.ko` **20,520 B**，SHA-256 `8bbb438a9f3d19f9e5593ad76412aa639501194c17f57741ea75a36569917762`；内嵌 blob 头 `a7r4_fl4_ko_blob.h` 109,229 B，SHA-256 `e5d970e9154d26e1a7aac4fd65abd68c6a6c39069bd6c3abd9757b04e90a87d7`。
- `kmod_manifest.json` 记录：R4A hook 基址与原始字节指纹、结构判定、重定位类型 `R_ARM_ABS32,R_ARM_CALL`、未定义符号 `kallsyms_lookup_name,on_each_cpu,printk,stop_machine`、模块名 `a7r4_fl4h`、`.gnu.linkonce.this_module` 大小 `0x13c`、`init_module` 重定位在 `0xbc`。
- Gamma 入口补丁：site `0x63e2ac4c` 写入 `b.w 0x639c00d0`（原 R4 编码对照已记录在 `derive_full_offsets.py`/`verify_full_port.py` 中），cave `0x639c00d0` 为 16 B 零间隙内放置跳板；跳转常量使用 R4A 的 `0x63b10f0d`/`0x63dee283`/`0x63b133e9`/`0x63c36195`/`0x63e1d37d`。
- 该 KO 无任何 `A7R4A_PORT` 或禁用标记，完整内嵌进 stage2 `.so`。

### 3.2 双 HUD 与回放 FB

- `a7r4_dual_hud.c` 地址已按 R4A 偏移表改写：`LIBOBJ_GET_RESID_GOT 0x013b0fe0`、`LIBOBJ_REC_DTOR_GOT 0x013b0f3c`、`LIBOBJ_GET_RESID_REAL 0x0086dae1`、`LIBOBJ_REC_DTOR_REAL 0x0086dad3`、`LIBOBJ_PARSER_CALL_RET 0x005f656e`、`VU2_GET_LAYOUT_MODE_GOT 0x00a6abd8`、`VU2_GET_LAYOUT_REAL 0x00408901`、`VU2_LEVEL_ROUTE_SLOT 0x009f26cc`、`VU2_LEVEL_ROUTE_REAL 0x00199f95`、`VU2_GATE1_CALL_RET 0x00215064`。载荷与上游逐字节一致（换行规范化后比较；载荷实际提取 2,730 B）。
- `a7r4_fb.c` / `a7r4_fbprobe.c` 使用 R4A `libObj.so` ioctl GOT `0x013b35d0`，FB 翻转/回退/PA 常量按上表 `CARRY_R4` 处理；动态 `/proc/udm/dmm_units` 解析保留为主路径。**FB 真实物理地址只在静态假设层面成立，实机是否命中正确表面未验证。**
- `remote_key_probe.py` 的 `A7R4A_REMOTE_EXPERIMENTAL` 卫兵已移除；`0x1a00000d..0x1a000031` 键码常量在 R4A `libObj.so` 文件偏移 `0x142e7f8` 等位置逐字出现（静态证据，不证明实机响应）。

---

## 4. 源码/二进制产物与宿主树

| 产物 | 大小 | SHA-256 |
|---|---:|---|
| `rev2/main/port/build/addon_a7r4a_stage1.so` | 187,444 B | `49b23c0d6ea507908004bbd2d7649dcfa358e11a69d258cc5f76d067c3bca61c` |
| `rev2/main/port/build/addon_a7r4a_stage2.so` | 711,268 B | `21dc4e15e3cb6db760df2e18ce266aecd4bec1c81898fa1f2d7d117fcad303b0` |
| `rev2/main/kmod/build/a7r4_fl4.ko` | 20,520 B | `8bbb438a9f3d19f9e5593ad76412aa639501194c17f57741ea75a36569917762` |
| `rev2/main/host/toolkit/profiles/a7r4a_v111.json` | 4,076 B | `605a7b43dc5f03ebd6f69fc05e7e737cf197533923bbdfc207451513d53b8299` |

- `.so` 构建参数：`-target arm-linux-gnueabi -mcpu=cortex_a9 -mfloat-abi=soft -shared -fPIC -O2 -nostdlib -ffreestanding -fno-builtin -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables -fvisibility=hidden -Wall -Wextra -Werror -Wno-unused-parameter -Wl,-z,now -Wl,-Bsymbolic -Wl,--no-as-needed`；**不含 `-DA7R4A_PORT`**；链接 `inputs/r4a_111/rootfs/lib/{libc-2.11.2.so,libdl-2.11.2.so,libpthread-2.11.2.so}`；构建后仍按上游约定把 `DT_RELCOUNT` 改为 `DT_DEBUG`。
- 生成源码树 `rev2/main/port/src/**` 共 **39 文件**（`port/manifest.json` 记录逐文件哈希与全部改写）；stage1/stage2 均未含 `A7R4A_PORT`、`FAIL_CLOSED`、`A7R4A_*_DISABLED` 等标记；stage2 确实嵌入 R4A KO 字节、双 HUD payload 字节及 `a7r4_fl4h` 模块名。
- 宿主树 `rev2/main/host/`：
  - `a7r4a.sh`：`push`/`crash`/`log`/`probe`/`remote` 入口（仅供用户本人在授权主机运行，本轮未执行）；
  - `toolkit/tools/` 与 `vendor/`：9 个适配文本文件、30 个复制文件（vendor 原样）、3 个构建产物（两个 `.so` 与 `a7r4_fl4.ko`），原上游 R4 预编译 `.so/.ko` 不复制（`not_copied` 记录）；
  - `camera_link.py` 保留 vendored 依赖搜索路径，`_BUILD_MODEL_PREFIX = {"39103": "ILCE-7RM4A"}` + `_read_build_id_via_terminal` 回退解决 `/version.txt` 路径读取；profile 为 `a7r4a_v111.json`（model/model_match `ILCE-7RM4A`、firmware `1.11`、R4A libc/libdl 地址与 fixtures 哈希）。`verified=true` 仅表示“按 R4A 1.11 库静态解析”，**不是实机验收**。
  - SD loader 源码上游仓库缺失，`build_sd_loader.py`/`make_sd_card.py` 的编译/制卡分支仍不可用；`toolkit/profiles/a7r4a_v111.json` 的 `sd_loader.fsys` 5 个结构字段偏移（`0xA/0x250/0x254/0xDE8/0xE1C`）沿用 R4 profile（未对 R4A 重新推导）。主路径仍是 USB Service Mode `quick_push`。

---

## 5. 验证结果

- 脚本：`rev2/main/tools/verify_full_port.py`
- 结果：**183 PASS / 0 FAIL，`ok=true`**；JSON：`rev2/main/evidence/verify_full_port.json`，根目录副本 `analysis/A7R4A_FW1.11_A7R4-Addon_full_port_verified_20261223.json`。
- 覆盖：输入哈希、R4A `av-cam` 指纹/反汇编、KO 重定位/模块名/补丁/结构、blob/ELF、移植源码 manifest 逐文件哈希与标记清零、85 行内联表、SYSSND 新旧值断言、双 HUD 载荷与 UXC 相等、stage1/stage2 ELF 属性和内嵌内容、宿主 profile 哈希/字段、宿主文件复制/构建哈希与 Python 语法、remote 卫兵移除等。
- 本轮在最后一次审计中发现并修复了 `SYSSND` 自检行遗漏，随后删除了自己生成的 `rev2/main/{port,host,evidence/verify...}` 和根 JSON，重新生成全部下游产物并再次核验通过；旧的 `out/`、`tools/`、旧报告/旧证据均未覆盖。

---

## 6. 未验证项与风险（必须保留）

1. **全线未实机**：尚未证明相机 `im.elf` 接受该 `.so` 的 `dlopen`（`/tmp_bt` 路径）、构造函数自检结果、菜单/按键/菜单触摸/快门音效/回放对焦框/LUT/双 HUD 的任何实际行为、崩溃/重启/稳定性。
2. **去除 fail-closed 的代价**：kmod/LUT/dual_hud/fb/fbprobe 现在会实际进入各自路径；若 R4A ABI/结构假设不成立，不再有返回 -1/0 的安全网，可能直接失败或崩溃。
3. **`CARRY_R4` 6 项（FB 翻转单位/回退物理地址/legacy PA 宏）**：来自 R4 1.20；R4A 仅证实显示参数表一致、`dmm.ko` 存在、动态解析代码保留，未观察运行时 `/proc/udm/dmm_units` 内容与翻转表面。
4. **结构假设**：`STRUCT_OK` 与 72+ 项定位依赖 Thumb token/布局相似度；`CONST_KEEP 235` 中的结构偏移/事件/资源 ID 等按 R4 值保留，未重新推导 R4A 结构布局。
5. **`CROSS_CHECK_UNUSED` 3 个未引用宏**仍为旧 R4 值；无运行引用，不影响编译产物，但源码文本静态审计可见。
6. **SD loader**：上游无 `sd_loader.c`，未重建；`sd_loader.fsys` 5 个字段偏移沿用 R4；`build_sd_loader.py`/`make_sd_card.py` 流程未完成适配。`analyze_libs.py` 仅做了 profile 路径替换，其 R3 参考表未改。
7. **构建验证范围**：只证明可生成合法 ARM32 soft-float ELF、动态元数据/依赖/符号闭合；链接使用静态 `rootfs/lib` 副本，不证明机身 `/lib` 的实际加载/重定位。`libc svc_off=0x24F78` 由前轮移植常量 + 字节复核，远程 syscall 寄存器约定依赖上游模板。
8. **侧边会话记录中的其他上游行为问题**（例如既有自检失败回退/持久化 Backup 写入等）不属于本次 main 地址移植范围；本树保留上游 `714c626` 原逻辑。实际部署前仍需逐项评估。

---

## 7. 复现与文件索引

在工作目录 `<workspace>` 下，按顺序执行（所有脚本均采用独占创建；重跑前须自行移走自己生成的旧 `rev2/main/{evidence,port,host,...}` 输出，不要覆盖旧报告/旧证据）：

```powershell
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/derive_full_offsets.py
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/build_kmod_r4a.py       # 首次需先生成 kmod；脚本自身拒绝已存在目标
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/port_sources_full.py
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/build_port_so_full.py
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/adapt_host_full.py
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/verify_full_port.py
```

（本次实际生成顺序为：先已有 `kmod/`，随后 `derive → port_sources → build_port_so → adapt_host → verify`；`build_kmod_r4a.py` 生成 `kmod/build/a7r4_fl4.ko` 与 blob 头，驱动后续步骤。重跑前须理解各脚本的独占输出约束。）

关键路径：

- `rev2/main/evidence/offsets_addon_r4a_full.json` — 418 项偏移表 + 85 行内联表
- `rev2/main/evidence/full_offsets_evidence.json` — 输入 SHA/fingerprint/UXC/显示表/overrides 证据
- `rev2/main/evidence/verify_full_port.json` — 183 项自断言明细
- `rev2/main/port/manifest.json`、`rev2/main/port/build/build_manifest.json` — 源码改写与产物构建清单
- `rev2/main/kmod/kmod_manifest.json` — R4A FL4 hook/结构/重定位清单
- `rev2/main/host/host_manifest.json` — 宿主适配清单与 `host_facts`
- `rev2/main/host/a7r4a.sh` — 用户侧入口（**仅用户本人授权运行，本轮未执行**）
- `analysis/A7R4A_FW1.11_A7R4-Addon移植_20261223.md`、根 `README.md`、`out/` — 旧 fail-closed 轮次资料，保留不覆盖；本报告对应的新交付在 `rev2/main/`
