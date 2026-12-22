# weixin-pad · 微信平板协同模式 (Zero-Hook Zygisk 模块)

免 LSPosed / Xposed 框架的轻量级 **Magisk (Zygisk) 原生模块**：让微信将安卓手机识别为**平板/折叠屏协同端**（实现主力手机 + 副手机双设备同账号同时在线），同时 **100% 保持原生手机单栏竖屏 UI 排版**。

---

## 核心特性

- **真·零方法 Hook & 即时自卸载 (`DLCLOSE_MODULE_LIBRARY`)**
  - 不依赖 LSPosed、不加载任何注入 DEX、不挂任何 Java `ArtMethod` / Native Inline / PLT Hook。
  - 在微信进程孵化阶段仅执行属性写时复制与静态字段初始化，随后在微信 `Application` 与安全库加载前由 Zygisk 直接将模块 `.so` 从进程内存彻底 `dlclose` 卸载（运行时 `/proc/self/maps` 零模块残留）。
- **进程级 `/dev/__properties__` 写时复制 (Copy-On-Write)**
  - 仅在 `com.tencent.mm`（含 `:push` 等非隔离进程）私有虚拟内存页内通过 `MAP_PRIVATE | MAP_FIXED` 覆写 `ro.product.*` 与 `ro.build.fingerprint`（写后立即恢复 `PROT_READ` 只读权限）。
  - **零全局副作用**：绝不修改全局 `system.prop`，不影响银行 App、NFC 门禁/公交、相机水印及系统服务。
  - **Java & Native 风控一致**：JNI 同步更新 `android.os.Build` 静态字段，使 Java 层与底层 Bionic `__system_property_*`（含 `normsg` `<softtype>` 采集项）读到的 `SM-F9560 (q6q)` 指纹完全一致。
- **原生手机排版零 UI 副作用**
  - 采用三星折叠屏特征（`SM-F9560`）触发微信折叠屏协同登录链路（`isFoldable = true` 且 `isTablet = false`），不修改屏幕 `smallestScreenWidthDp`，无强制横屏、无分屏错位，聊天底部语音上滑取消/转文字保持手机原版交互。
- **外科手术式 `.auth_cache` 机型缓存自清理**
  - 自动检测并仅清理微信 `.auth_cache` 中过期的 `MODEL` 与 `f` 两个机型缓存子目录，**完整保留 `DEVICE_ID`、`mmguid`、`MicroMsg/autoauth.cfg` 登录凭证与聊天数据库**（完美兼容“高版本扫码登录后保数据降级安装”场景）。
- **多用户 / 双开分身精细控制 & 16 KiB 页对齐**
  - 支持通过 `config.prop` 按 Android 用户空间（如仅双开分身 `users=999`）独立控制；原生双架构（`arm64-v8a` / `armeabi-v7a`）编译，默认 `16 KiB` ELF 页对齐，兼容 Android 7.0 ~ Android 17。

---

## 安装与使用

### 1. 环境要求
- Magisk v26.0+（已在设置中开启 **Zygisk**），或 KernelSU / APatch + **ZygiskNext / ReZygisk**。
- **无需**安装 LSPosed。

### 2. 刷入模块
1. 前往 [Releases](https://github.com/laorentou666/weixin-pad/releases) 下载最新 `wxpad-zygisk-v*.zip`。
2. 在 Magisk / KernelSU 管理器中选择从本地刷入并**重启手机**。
3. 打开未登录的微信，登录页即会出现副设备协同登录入口（拉起二维码由主力机微信扫码确认登录）。

> **关于旧版本微信（如 8.0.61 GP 版）提示“版本过低”的说明**：
> - 直接扫码登录建议使用当前服务端允许直登的正式版（如 `8.0.78+`）。
> - 若需停留旧版（如 `8.0.61`），请**先确保本模块已刷入生效** → 安装新版微信完成平板扫码登录 → 再保数据降级覆盖安装回目标旧版本（模块不会删除已生成的 `DEVICE_ID` 与 `autoauth.cfg` 会话）。

---

## 可选配置 (`config.prop`)

配置文件位于手机 `/data/adb/modules/wxpad_zygisk/config.prop`，修改后**无需重启手机**，强行停止微信重开（或在管理器中点击模块的 **操作 / Action** 按钮）即可生效：

```ini
# 总开关：1 = 启用，0 = 暂停伪装
enabled=1

# 生效的 Android 用户空间 ID：
#   all   = 对所有空间的微信均生效（默认，适合整机作为副设备平板登录）
#   999   = 仅对双开分身空间（如 User 999）生效，主空间 User 0 保持普通主力机微信
#   0,999 = 指定多个用户空间（逗号分隔）
users=all
```

---

## 从源码编译

需要 Android NDK r26+（或 [topjohnwu/ondk](https://github.com/topjohnwu/ondk)）及 Python 3：

```bash
export ANDROID_NDK_HOME=/path/to/android-ndk
./module-src/build.sh
```

构建脚本会自动运行 Bionic C++20 单元与写时复制集成测试、编译双架构 `.so`、审计 ELF 导出符号与 16 KiB 页对齐，并在 `dist/` 目录输出可刷入的 Magisk ZIP 包及 `.sha256` 校验文件。

---

## 免责声明

本项目仅供个人在自有设备上进行 Android 系统兼容性与多端协同技术研究学习使用，严禁用于任何违法违规或商业外挂用途。修改客户端运行环境可能违反目标应用服务协议并存在账号风控风险，使用者须自行评估并承担全部责任。

友情支持：[linux.do](https://linux.do)
