## B Music

轻量音乐播放器

<a href="https://cubk1.github.io/b-music/ai-usage/">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://cubk1.github.io/b-music/ai-usage-dark.svg">
    <img alt="B Music 使用的 AI 模型和费用" src="https://cubk1.github.io/b-music/ai-usage-light.svg">
  </picture>
</a>

## 音源与 UID

- 在「设置 → 播放 → 音源解析」选择网易云官方或 GD Studio 的国内、国际、API 节点。手动选择 GD Studio 节点后优先使用该节点，失败时切换到其他 GD Studio 节点。自动模式先尝试网易云的完整音频。
- 点击右上角账户，从「UID」输入网易云数字 UID。公开歌单会显示在侧边栏。账户菜单可以打开公开主页、刷新歌单或更换 UID。私密歌单和账号操作需要网易云登录。
- 右上角账户菜单可以添加和切换登录账户或 UID 档案。登录会话分别加密保存。
- 搜索框支持输入数字 ID 后选择歌曲或歌单，也支持 `song:123`、`playlist:123` 后回车直达。搜索框为空时可查看或清空最近的搜索记录。
- Windows 和 Android 可从搜索框旁的扬声器图标打开听歌识曲。点击「开始识曲」后采集约 6 秒系统播放音频，在本机生成指纹并提交到网易云曲库匹配。Android 需要 10 或更高版本，并需要系统授权和声音来源应用允许捕获。
- 歌曲右键菜单可以复制歌曲名、歌手或专辑名。全屏播放器左上角齿轮和「设置 → 歌词」都可以切换「经典样式」与「流体样式」。背景可选封面模糊、流体配色或纯色。背景流动、随音乐跳动、逐字高亮、弹簧滚动、聚焦模糊和封面缩放也可分别开启或关闭。
- Windows 支持 SMTC，macOS 和 Linux 支持系统媒体控制。常规播放会在当前曲目尾段预载下一首网络歌曲，提前读取不超过 1 MiB。启用智能过渡时，符合条件的歌曲由智能过渡接管预载。
- 「设置 → 快捷键」支持修改快捷键。默认 `Ctrl+Alt+←/→` 切换上一首和下一首，`Ctrl+Alt+↑/↓` 提高和降低音量 5 个百分点，`Ctrl+Alt+P` 播放或暂停。Windows 下可在后台使用。右键点击快捷键可恢复默认。

GD Studio 节点协议和签名参考 [MyGo Music 网易云插件 Plus](https://github.com/xjh2009/mygo-music-netease-plus/tree/9a66ef2ce6be9230d4b145627f891f95d9cdd63c)。

## 请求日志

在 PowerShell 中从 Release 可执行文件所在目录启动播放器。

```powershell
Start-Process -FilePath .\b-music.exe -ArgumentList '--debug' -NoNewWindow -Wait
```

日志包含 API 域名、路径、HTTP 状态码、耗时及网络错误。音频流和下载记录显示服务器域名。URL 查询参数、请求和响应正文及 Cookie 都会被省略。

## 构建

```bash
pip install fonttools
```

### For VS2022

```bash
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
cmake --build build --config MinSizeRel
```

### For VS2026

```bash
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
cmake --build build --config MinSizeRel
```

## GitHub 发布

推送 Git tag 会自动构建 Windows x64、Linux x64／ARM64、macOS Intel／Apple Silicon 和 Android ARM64。所有构建成功后，GitHub Actions 会把各平台产物上传到该 tag 对应的 [Release](https://github.com/xjh2009/c-music/releases)。分支上的手动运行可检查构建并下载产物。

Windows 版启动时会检查正式发布，在「设置 → 通用」也可以手动检查。点「安装并重启」后，播放器会下载并校验 Windows 单文件，再替换当前运行的 EXE。支持自更新的正式发布使用 `v主版本.次版本.修订版本` 标签。

```bash
git tag v0.1.0
git push publish v0.1.0
```

将示例里的版本号换成实际版本，并把 `publish` 换成指向发布仓库的远程名称。Linux 构建面向 Ubuntu 22.04 或兼容的桌面发行版。下载 Linux 或 macOS 的单文件可执行程序后，可用 `chmod +x 文件名` 添加执行权限。

macOS 用户可以下载与芯片匹配的 `.dmg`，打开后将 `B Music.app` 拖入「应用程序」，然后在 Finder 里双击启动。应用包使用临时签名，首次启动如被系统拦截，可在「系统设置 → 隐私与安全性」选择「仍要打开」。

如需让 Android APK 支持跨版本直接覆盖安装，在仓库的 Actions secrets 配置 `ANDROID_KEYSTORE_BASE64`、`ANDROID_KEYSTORE_PASSWORD` 和 `ANDROID_KEY_ALIAS`。使用相同的签名密钥和一致的密钥库、密钥密码。默认生成使用本次构建签名的预览 APK。

## Android 试用包

使用 Android SDK Platform 34、Build Tools 34.0.0、NDK r29、JDK 和 Ninja。试用包支持 ARM64、Android 9 及以上和 OpenGL ES 3.0。在「设置 → 外观 → 屏幕方向」切换横竖屏。列表支持惯性滑动，歌曲列表的「···」和播放界面的评论按钮可直接打开操作菜单或评论。

开始播放后，Android 媒体会话会显示在通知栏和锁屏。通过系统控件可播放、暂停、切歌和调整进度，也可使用耳机媒体键。播放服务支持切到后台后继续播放。

```powershell
cmake -S . -B build-android/native -G Ninja -DCMAKE_BUILD_TYPE=Release `
    "-DCMAKE_TOOLCHAIN_FILE=<NDK 路径>/build/cmake/android.toolchain.cmake" `
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 -DANDROID_STL=c++_static
cmake --build build-android/native --target b-music
./android/package.ps1 -Sdk <SDK 路径> -BuildDirectory build-android/native -Output build-android/b-music-arm64-media.apk
```

同一构建目录会复用本地试用签名。
