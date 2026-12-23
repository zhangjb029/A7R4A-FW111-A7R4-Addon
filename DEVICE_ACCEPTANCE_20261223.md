# A7R4A FW 1.11 A7R4-Addon 完整移植实机验收记录（2026-12-23）

**证据等级：用户实机反馈。** 助手未连接相机/USB/设备；所有注入、操作、日志抓取均由用户本人在主机侧执行。本记录只复述用户报告和用户提供的日志片段，不扩写为助手回读、自动化实机测试或长期稳定性验收。

## 1. 验收对象

- 相机：ILCE-7RM4A，FW 1.11（build `39103_04.2025031501`）
- 宿主树：`rev2/main/host/toolkit/`（`a7r4a_v111.json` profile）
- 注入方式：USB Service Mode 纯 RAM 注入（`quick_push.py` / `inject_sd_loader.py`），未写 Flash
- 测试产物：
  - `port/build/addon_a7r4a_stage2.so`：711,268 B，SHA-256 `21dc4e15e3cb6db760df2e18ce266aecd4bec1c81898fa1f2d7d117fcad303b0`
  - `kmod/build/a7r4_fl4.ko`：20,520 B，SHA-256 `8bbb438a9f3d19f9e5593ad76412aa639501194c17f57741ea75a36569917762`
  - `host/toolkit/profiles/a7r4a_v111.json`：SHA-256 `605a7b43dc5f03ebd6f69fc05e7e737cf197533923bbdfc207451513d53b8299`
- 测试环境：相机卡含 `SHUTTER_SFX/` WAV 和 `LUT/custom-cubes.zplook` LUT 包；LUT 启动后由用户在 Tab7 打开内核模块开关

## 2. 用户实机测试结果

### 2.1 加载与自检

- 型号读取正确：`ILCE-7RM4A (build 39103_04.2025031501)`
- `A7R4_ADDON_ALIVE stage2a`
- `A7R4_SELFTEST_PASS`、`A7R4_CHK_BAD=0x0`
- 槽自检 `A7R4_CHK_SLOT_OK=0x16` / `TOTAL=0x16`（22 项通过；当前 maps 未映射 `viewUnified7.so`，3 项 `WB_*` 按设计 SKIP）
- `A7R4_FB_UNITS=0x2`、`A7R4_FB_FLIPA=0x22a87000`、`A7R4_FB_FLIPB=0x22b1d000`、`A7R4_FB_READY`
  - 说明：运行时 `/proc/udm/dmm_units` 解析成功，且 R4A 动态解析结果与静态 `CARRY_R4` 翻转面地址一致（用户实机日志证据）

### 2.2 Tab7 / 功能项（用户报告）

- **Tab7 正常出现，全部选项正常可用**
- 第一页前四项：工作正常
- 画幅遮罩两项：工作正常
- 第五页焦点包围：工作正常
- 其余选项：可正常操作
- 双 HUD、回放焦点框、触摸/手势等路径：用户报告功能正常；日志可见 `SDK_DUAL_PAYLOAD_OK=0x1`、`SDK_DUAL_HOOKS=0x1`、`SDK_MTOUCH_HOOKS=0x1`、`A7R4_PB_OPEN_HITS=0x6` / `A7R4_PB_CLOSE_HITS=0x6`

### 2.3 快门音效（用户报告：部分验收通过）

- SD 卡音效扫描：`SDK_SFX_SD_CNT=0x5`，成功发现并打开 `SHUTTER_SFX\shutter_custom*.wav`
- 选择 SD 音效后实机快门连续触发：`SDK_SFX_TRIG=0x1..0x5`，每次 `SDK_SFX_PLAY=0x9070000`（`kind_id=9`, `vol=7`, `rc_p=0`, `rc_r=0`）
- 用户确认**实机快门可以正常触发并播放自定义音效**
- 已知小问题：Tab7 中“试听当前快门音效”按钮无响应；日志无 `SDK_TAB7_EXEC=0x7f06`，说明菜单 style-4 直接执行项未进入 `mgr_exec_hook`，并非 ADF 音频播放失败。用户仍判定快门音效部分验收通过；该 UI 触发问题保留为后续可改进项

### 2.4 LUT（用户报告：通过）

放入 `custom-cubes.zplook` 后，在 Tab7 打开 LUT 内核模块并刷新/选择，日志：

```text
KMDBG=2_before_init
KMDBG=3_after_init
KMDBG_RC=0x0
SDK_KMOD=FL4_EMBED_OK
A7R4_LUTMOD_KMOD=0x1
LUTDBG_ABI=0x2
LUTDBG_CAPS=0xf
SDK_LUT_DRIVES=0x7
SDK_LUT_DEV=/dev/mmca
SDK_LUT_E=custom-cubes.zplook
LUTDBG_SCAN_SD=0x41
SDK_LUT_PACKS=0x1
LUTDBG_READ_PACK=0x0
LUTDBG_READ_LEN=0x7000
SDK_LUT_LOADED=0xbf17e86
SDK_LUT_ABI=0x2
SDK_LUT_READY=0x1000b
A7R4_LUTMOD=0x1
SDK_LUT_LIVE=0x82
SDK_TAB7_SET=0x7f0d000b
SDK_LUT_SEL=0xb
SDK_LUT_LIVE=0x86
SDK_LUT_CUR=0xb
SDK_TAB7_SET=0x7f160001
SDK_TAB7_SET=0x7f0e0000
SDK_TAB7_SET=0x7f0d0004
SDK_LUT_SEL=0x4
SDK_TAB7_SET=0x7f0e0013
SDK_LUT_CUR=0x4
```

内核侧：

```text
KL: a7r4_fl4: abi=2 gen=8 sel=4 mask=f fl=26 hooks=8,8,8,8 pp=0 prof=0 act=1 ...
KL: a7r4_fl4: calls=2628,3,4968,5298
KL: a7r4_fl4: smat=1141,-205,88,-52,1229,-154,70,-225,1179 ngrid=en:0 ptr:00000000
KL: a7r4_fl4: scoef=-46,-107,-73,-55,78,112,106,86
```

用户确认：LUT 包可被发现、加载、选择并调节参数，**全部功能通过验收**。

## 3. 总体验收结论（用户报告）

用户 2026-12-23 明确报告：**“全部功能通过验收”**。

覆盖范围（均按用户实机反馈记录）：

- stage2 加载、自检、Tab7 页面与全部选项
- 快门音效（实拍触发；试听按钮为已知小问题）
- 画幅遮罩与样式
- 回放焦点/双 HUD/菜单触摸/手势等
- 焦点包围（第五页）
- LUT 内核模块加载、`.zplook` 包扫描/加载/选择/实时生效与参数调节

## 4. 未覆盖与保留边界

- 本记录不扩展为长期稳定性、多次冷重启复现性、不同 SD 卡/固件/机型验收；
- 所有注入均为纯 RAM，`quick_push` 重启后撤销；未测试 Flash 写入、SD loader 或升级路径；
- 预听按钮 UI 触发问题保留；
- 静态报告中的其他未验证项（`CONST_KEEP` 结构假设、SD loader 缺失源码等）不因本次实机验收而自动消除；
- 原始离线构建核验仍以 `evidence/verify_full_port.json`（183 PASS / 0 FAIL）为准。
