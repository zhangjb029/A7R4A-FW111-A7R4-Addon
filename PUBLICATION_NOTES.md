# 发布脱敏说明

- 本仓库内容来自本地 A7R4A FW 1.11 完整移植交付树（`rev2/main`）的发布副本。
- 已处理：
  - 将文本、JSON 证据与构建清单中的本机工作区绝对路径改为相对路径或 `<workspace>` 占位符；
  - 重写 `tools/derive_full_offsets.py`、`tools/verify_full_port.py` 中的工作区绝对路径引用，改为从分析目录相对推导；
  - 将 `evidence/verify_full_port.json` 中的相机序列号 SHA-256 替换为 `<redacted-camera-serial-sha256>`；
  - 删除 `__pycache__`、`*.pyc` 等本地缓存；
  - 新增 `.gitignore` 与上游 MIT `LICENSE`。
- 未改变：
  - 预编译 `.so` / `.ko` 二进制保持设备实测版本与哈希不变；其调试信息中保留了构建时的源码目录字符串（仅含工作区目录名，不含用户名或序列号），以保证与验收记录哈希一致。
  - 报告的离线 183 项核验结果与用户实机验收记录保持原样。
