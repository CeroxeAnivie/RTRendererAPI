# RTRendererAPI

**由 Java 驱动的硬件光线追踪渲染库**

保留式场景 / RTXPT 路径追踪 / 原生窗口呈现 / GPU 光照信号

![Java](https://img.shields.io/badge/Java-25%2B-orange?style=flat-square&logo=openjdk&logoColor=white)
![Platform](https://img.shields.io/badge/Platform-Windows%20x64-lightgrey?style=flat-square&logo=windows&logoColor=white)
![GPU](https://img.shields.io/badge/GPU-NVIDIA%20RTX-76B900?style=flat-square&logo=nvidia&logoColor=white)
![Graphics API](https://img.shields.io/badge/Graphics-D3D12%20%2F%20DXR-0078D4?style=flat-square)
![Build](https://img.shields.io/badge/Build-Gradle-02303A?style=flat-square&logo=gradle&logoColor=white)
[![License](https://img.shields.io/badge/License-Apache_2.0-blue.svg?style=flat-square)](LICENSE)

---

> **简介**
>
> RTRendererAPI 8.0.0 让 Java 应用把网格、实例、材质、光源和相机交给 NVIDIA RTXPT。桌面应用可以用它渲染并直接显示完整画面；已有渲染器也可以只取 GPU 光照信号，继续用自己的管线合成。
>
> **推荐场景**：Java 桌面渲染器、实时 RTX 场景预览、已有渲染管线的 GPU 光照集成。

---

### ✨ 核心亮点

- 🧩 **保留式场景**：提交一次网格并在多个实例间共享。场景事务只更新有变化的资产和实例，帧请求单独提交相机、尺寸和时序。
- 🚀 **完整路径追踪**：原生 RTXPT 负责渲染和窗口呈现。DLSS 重建、帧生成、Reflex 等能力按会话配置和硬件选择。
- 💧 **介质传输**：支持折射、RGB 吸收和嵌套介质，可运行[原生光学场景示例](examples/native-scenes/README.md)查看效果。
- 🔗 **独立光照**：宿主可请求直接光、介质等信号，通过 GPU 共享资源和 fence 接收结果，不需要回读到 CPU。宿主负责最终合成和按 GPU 完成时间归还租约。
- 📊 **结构化诊断**：分别读取功能请求、原生运行状态和帧执行证据。诊断可按需开启，不依赖解析日志文本。
- 📦 **预编译运行时**：后端 JAR 自带原生运行时，应用不用安装 RTXPT SDK 或手工部署 DLL。

### 🧩 支持范围

| 项目 | 8.0.0 要求 |
| --- | --- |
| Java | Java 25 或更高版本 |
| 平台 | Windows x86_64 |
| GPU | 支持硬件光线追踪的 NVIDIA RTX GPU；可选 RTX 能力由运行时探测 |
| 图形 API | Direct3D 12（D3D12）与 DirectX Raytracing（DXR） |
| 完整画面 | RTXPT 原生窗口呈现，可显式隐藏窗口 |
| 宿主合成 | 有限光照 GPU 输出，通过 `LightingFrameLease` 交接 |

---

## 🚀 快速开始

### 📦 添加依赖

以下示例从 Maven Local 读取 8.0.0。使用源码时，先按下方的构建步骤安装两份制品。

**Maven**

```xml
<dependency>
    <groupId>top.ceroxe.rt</groupId>
    <artifactId>renderer-rtxpt</artifactId>
    <version>8.0.0</version>
</dependency>
```

**Gradle Kotlin DSL**

```kotlin
repositories {
    mavenLocal()
    mavenCentral()
}

dependencies {
    implementation("top.ceroxe.rt:renderer-rtxpt:8.0.0")
}
```

`renderer-rtxpt` 会带入同版本的 `renderer-api`。JAR 包含预编译运行时；应用不用安装 RTXPT SDK 或运行 shader 编译器。

### 🖼️ 渲染第一帧

将程序放在应用的 Java 源集，通过 `rtrenderer_jvm_host.exe` 启动应用的 `main`。`RtxptRuntime.jvmHostExecutable()` 从包内提取并返回宿主路径；JVM 和应用参数用 `RTR_JVM_*` 传递，见[启动步骤和参数](docs/runtime-distribution.md)。

1. 用 `RtxptRenderers.openOfficial(RendererConfig.pathTracedPresentation())` 创建官方渲染会话。
2. 用 `SceneTransaction` 提交网格、材质、实例和光源。
3. 用 `RenderFrameRequest` 提交相机、画面大小和场景版本，在原生窗口看到渲染结果。持续处理窗口与帧提交；最后在创建会话的线程上关闭。

可以直接从仓库运行[玻璃和嵌套介质示例](examples/native-scenes/README.md)，也可以把示例的场景数据换成应用自己的模型。若应用自己绘制最终画面，改用 `RtxptRenderers.openNativeLighting(...)`，按[有限光照契约](docs/Java.md#输出与生命周期)提交和归还信号。解析 beauty 是另一个显式选项，见[三种渲染路线的区别](docs/official-rendering.md)。

---

## 📁 项目结构

```text
renderer-api/                    Java 场景、帧、资源和生命周期契约
renderer-rtxpt/                  Java 后端、JNI、独立光照 shader 和运行时打包
examples/                        原生窗口和宿主 GPU 合成示例
gradle/published-consumer-smoke/ 独立 Maven 消费方验证
tools/                           源码构建、运行与验收工具
docs/                            接入指南、API 参考和升级说明
```

---

## 🛠️ 构建与验证

从仓库根目录运行。CPU 检查只需要 Java 25 和 Gradle 依赖，不打开窗口：

```powershell
.\gradlew.bat check --no-daemon --no-parallel --max-workers=1
```

要构建原生运行时和安装本地 Maven 制品，先按[源码工具说明](tools/README.md)准备锁定的 RTXPT 源码和 Windows 工具链，再执行：

```powershell
.\gradlew.bat publishToMavenLocal --no-daemon --no-parallel --max-workers=1
```

两个模块均写入 Maven Local 的 `top.ceroxe.rt` 组，版本为 `8.0.0`。此命令不会发布到 Central。

要分发已经验收过的原生运行库，在上面的命令后加 `"-PpreparedRtxptRuntime=D:/release/runtime"`。目录须同时包含 `bin` 和 `Assets`，包括预编译 shader。打包直接读取这份运行库，沿用相同的文件筛选、完整性检查和 SHA-256 清单。

---

## 📚 文档

- [Java 接入](docs/Java.md)：场景、帧、配置和输出生命周期。
- [API 参考](docs/Java-API-Reference.md)：公开类型与源码。
- [诊断接口](docs/rtxpt-diagnostics.md)：采集级别、游标与计时边界。
- [兼容性与升级](docs/COMPATIBILITY.md)：8.0.0 的破坏性变更和迁移方式。

---

## 🔐 许可证

适配代码采用 [Apache-2.0](LICENSE)。上游组件遵守各自许可证，见[第三方声明](THIRD_PARTY_NOTICES.md)。漏洞报告方式见[安全策略](SECURITY.md)。
