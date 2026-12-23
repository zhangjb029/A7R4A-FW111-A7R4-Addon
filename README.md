# rev2/main — A7R4A FW 1.11 完整移植交付树

**结果**：离线静态解析 + R4A FL4.KO/双 HUD 载荷重建 + 全量源码改写 + Zig 交叉编译 + 宿主工具/Profile 适配 + 183 项自断言全部通过（**183 PASS / 0 FAIL，ok=True**）。

**实机验收（用户报告，2026-12-23）**：用户已完成 USB Service Mode 纯 RAM 注入实测并报告**全部功能通过验收**（Tab7 全部选项、遮罩、焦点包围、快门音效实拍播放、LUT `.zplook` 加载/选择/生效）；已知小问题为 Tab7 快门音效“试听”按钮无响应（实拍正常）。详见 `DEVICE_ACCEPTANCE_20261223.md` 与 `evidence/user_acceptance_20261223.json`（证据等级：用户实机反馈，助手未连接设备）。

- 目标：上游 `Kailujiang/A7R4-Addon`（`714c626`，R4 1.20）→ **ILCE-7RM4A FW 1.11**（build `39103_04.2025031501`）。
- **无 fail-closed**：不再有 `A7R4A_PORT` 卫兵、禁用宏、空 blob/payload 桩或默认拒绝的 `remote_key_probe.py`；12 个原 `FAIL_CLOSED` 定义已按 `FIX 6 / CARRY_R4 6` 处理（`unresolved = []`）。
- **仅离线**：未连接相机、USB，未运行任何宿主工具脚本，未注入/刷写/写入设备。

## 交付入口

| 路径 | 内容 |
|---|---|
| `REPORT.md` | 完整中文报告：证据、地址、构建哈希、验证、未验证风险与复现 |
| `host/toolkit/` | 适配后的宿主工具树（`profiles/a7r4a_v111.json`、vendor、tools、build） |
| `host/a7r4a.sh` | 宿主入口脚本（**仅用户本人授权下运行**） |
| `port/build/addon_a7r4a_stage1.so` | 187,444 B，SHA-256 `49b23c0d6ea507908004bbd2d7649dcfa358e11a69d258cc5f76d067c3bca61c` |
| `port/build/addon_a7r4a_stage2.so` | 711,268 B，SHA-256 `21dc4e15e3cb6db760df2e18ce266aecd4bec1c81898fa1f2d7d117fcad303b0` |
| `kmod/build/a7r4_fl4.ko` | 20,520 B，SHA-256 `8bbb438a9f3d19f9e5593ad76412aa639501194c17f57741ea75a36569917762` |
| `evidence/offsets_addon_r4a_full.json` | 418 定义 + 85 行内联表（含补齐的 stage1/stage2 6 条 SYSSND 行） |
| `evidence/verify_full_port.json` | 自断言明细（另存根 `analysis/A7R4A_FW1.11_A7R4-Addon_full_port_verified_20261223.json`） |

旧 `README.md`、`out/`、`tools/`、旧 `evidence/` 及旧根报告保留为上一轮 fail-closed 证据，不代表本树。

## 复现（工作目录 `<workspace>`）

输出均独占创建，重跑须先移走自己生成的旧输出（不要覆盖旧证据/报告）：

```powershell
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/derive_full_offsets.py
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/build_kmod_r4a.py
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/port_sources_full.py
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/build_port_so_full.py
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/adapt_host_full.py
python analysis/a7r4a_fw111_a7r4_addon_port_20261223/rev2/main/tools/verify_full_port.py
```

注意：本树仅完成离线层；删除 fail-closed 后所有模块会尝试真实路径，实机风险与未验证项见 `REPORT.md` 第 6 节。


## 发布与脱敏说明

公开副本已去除本机绝对路径与相机序列号哈希，详见 `PUBLICATION_NOTES.md`。上游 `Kailujiang/A7R4-Addon` 的 MIT 许可证见 `LICENSE`。
