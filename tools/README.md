# 源码工具

使用 Maven 或成品 JAR 接入渲染 API，无需运行这些脚本，也无需安装 RTXPT SDK、CMake 或 Python。这里的工具供源码构建、扩展开发、测试和打包使用。

## 构建

| 工具 | 用途 |
| --- | --- |
| [Prepare-RtxptUpstream.py](Prepare-RtxptUpstream.py) | 从锁定的 Git 对象导出 RTXPT 与子模块 |
| [assert_rtxpt_upstream.py](assert_rtxpt_upstream.py) | 检查官方源码及子模块身份 |
| [assert_rtxpt_authorized_patches.py](assert_rtxpt_authorized_patches.py) | 审计构建副本获准使用的启动、网络、运行时、窗口、shader 与 D3D12 缓存变体 |
| [build_rtxpt_upstream.py](build_rtxpt_upstream.py) | 构建上游 RTXPT 目标 |
| [build_rtxpt_bridge.py](build_rtxpt_bridge.py) | 构建外部 JNI 适配层与运行时 |
| [install_dxc.py](install_dxc.py) | 安装并校验 DXC 1.10.2611.19 |
| [build_adapter_shaders.py](build_adapter_shaders.py) | 编译独立适配层 shader |
| [Build-PrecompiledRuntime.py](Build-PrecompiledRuntime.py) | 准备并校验发行包预编译缓存输入 |
| [invoke_bounded_build.py](invoke_bounded_build.py) | 设置构建命令的进程树内存上限 |
| [privacy.py](privacy.py) / [privacy_check.py](privacy_check.py) | 脱敏派生报告，并检查暂存内容、待推送历史和所有公开 refs |

各脚本的 `--help` 定义输入。SDK 和工具链路径通过参数或脚本支持的环境字段传入，不把机器专用路径写入工程。运行时布局见[运行时与 JVM 宿主](../docs/runtime-distribution.md)，扩展边界见[SDK说明](../docs/rtxpt-release-sdk.md)。

Python 构建辅助脚本要求 Python 3.12 或更高版本，只使用标准库。Maven 或成品 JAR 用户无需安装 Python。

适配层 shader 与运行时预编译缓存统一使用微软 DXC 1.10.2611.19。首次源码构建时会校验并下载官方发布包；网络需要代理时，可运行 `python tools/install_dxc.py --proxy <代理地址>`，也可通过 `HTTPS_PROXY` 或 `HTTP_PROXY` 提供代理地址。

## 运行与检查

| 工具 | 用途 |
| --- | --- |
| [invoke_rtxpt_host.py](invoke_rtxpt_host.py) | 从专用宿主启动指定 Java 主类 |
| [invoke_native_scene_demo.py](invoke_native_scene_demo.py) | 启动一个原生场景示例 |
| [check_file_naming.py](check_file_naming.py) | 检查项目路径命名 |
| [Compare-HdrSignals.py](Compare-HdrSignals.py) | 比较 HDR PFM 信号与数值误差 |

`check` 运行 CPU 契约检查，不启动图形会话。原生检查需要匹配的 SDK、运行时和 NVIDIA GPU；按[原生回归工作流](../.github/workflows/native-rtx.yml)准备运行时，再按涉及的功能串行运行对应检查。

`test_*.py` 提供网格输入租约、场景表上传、宿主光照数据和流式场景的专项检查。使用 `Compare-HdrSignals.py` 比较 HDR 数值输出。

提交前可用 `python tools/privacy_check.py --staged` 检查暂存文件，扫描可达 branches/tags 用 `python tools/privacy_check.py --all-history`；Python 命令不要求安装包依赖。推送门禁由仓库所有者按团队策略安装 Git hook 或设置服务端规则，单靠未安装的仓库文件不能强制执行。CI 只运行明确配置的构建检查。日志、原始性能采样和原生 dump 留在本机忽略目录，不加入版本控制。

## 构建内存

```console
python tools/invoke_bounded_build.py --file-path ./gradlew.bat --argument-list check --no-daemon --console=plain --no-parallel --max-workers=1
```

默认工作目录为仓库根目录。工具为 Python 启动器预留 0.5 GiB，其余作为子进程树的提交内存上限。

生成包、临时脚本、原始日志和测量不提交到源码仓库；本地质量记录可放在被忽略的 `docs/quality/`。
