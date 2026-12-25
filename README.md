# RTRendererAPI

> 由 Java 驱动的硬件光线追踪渲染库。提交一次场景，逐帧更新相机和变化的对象。可以直接呈现，也可以把光照接回自己的渲染管线。

![Java](https://img.shields.io/badge/Java-25%2B-orange?style=flat-square&logo=openjdk&logoColor=white)
![Platform](https://img.shields.io/badge/Platform-Windows%20x64-lightgrey?style=flat-square&logo=windows&logoColor=white)
![GPU](https://img.shields.io/badge/GPU-NVIDIA%20RTX-76B900?style=flat-square&logo=nvidia&logoColor=white)
![Graphics API](https://img.shields.io/badge/Graphics-D3D12%20%2F%20DXR-0078D4?style=flat-square)
![Build](https://img.shields.io/badge/Build-Gradle-02303A?style=flat-square&logo=gradle&logoColor=white)
[![License](https://img.shields.io/badge/License-Apache_2.0-blue.svg?style=flat-square)](LICENSE)

---

[接入依赖](#dependency) · [第一帧](#first-frame) · [源码构建](#local-build) · [文档索引](docs/Home.md) · [贡献指南](CONTRIBUTING.md)

### ✨ 核心能力

- **保留式场景**：网格、材质、实例和光源按事务提交，相机与画面参数按帧更新。
- **完整路径追踪**：RTXPT 原生窗口呈现；DLSS、帧生成和 Reflex 等能力按会话请求并由运行时探测。
- **介质传输**：支持折射、RGB 吸收和嵌套介质。
- **独立光照**：通过共享 GPU 资源和 fence 交接光照信号，宿主按 GPU 完成时间归还租约，无需 CPU 回读。
- **预编译运行时**：后端 JAR 自带 Windows 运行时，消费方无需安装 RTXPT SDK 或 shader 编译器。

### 🧩 支持范围

| 项目 | 8.0.0 |
| --- | --- |
| Java | Java 25 或更高版本 |
| 平台 | Windows x86_64 |
| GPU | 支持硬件光线追踪的 NVIDIA RTX GPU |
| 图形 API | Direct3D 12 与 DXR |

<a id="dependency"></a>

## 🚀 接入依赖

8.0.0 的目标 Maven Central 坐标为 `top.ceroxe.rt:renderer-rtxpt-adapter:8.0.0`。应用只需依赖 `renderer-rtxpt-adapter`，它会带入同版本的 `renderer-api`。只声明场景与接口的库可以单独依赖 `renderer-api`。Central 当前尚无 8.0.0 制品；源码开发联调见[本地构建](#local-build)。

**Maven**

```xml
<dependency>
    <groupId>top.ceroxe.rt</groupId>
    <artifactId>renderer-rtxpt-adapter</artifactId>
    <version>8.0.0</version>
</dependency>
```

**Gradle Kotlin DSL**

```kotlin
repositories {
    mavenCentral()
}

dependencies {
    implementation("top.ceroxe.rt:renderer-rtxpt-adapter:8.0.0")
}
```

<a id="first-frame"></a>

## 🔦 从依赖到第一帧

发行包由应用自己的 JVM 加载，不需要开发宿主。先在应用中运行以下代码，确认能找到并解包预编译运行时。成功时打印本机的 `bin` 目录；这一步不创建设备。

```java
import top.ceroxe.rt.renderer.rtxpt.RtxptRuntime;

void main() {
    System.out.println(RtxptRuntime.binDirectory());
}
```

接下来按应用需要选择输出方式：

| 目标 | 可运行代码与预期结果 |
| --- | --- |
| 提交一帧 | 运行[独立消费者](gradle/published-consumer-smoke/src/main/java/consumer/PublishedRendererConsumer.java)的 `main`。示例提交一个红色自发光三角形，等待 GPU 完成，检查场景版本与帧序号后输出 `PUBLISHED_RENDERER PASS` 并退出。 |
| 在现有窗口合成 | 阅读[光照帧生命周期](docs/Java.md#输出与生命周期)和 [OpenGL 消费示例](examples/native-lighting-opengl/GlLightingPacketConsumer.java)。同一块 GPU 上等待就绪信号，完成读取后再提交完成信号。 |
| 交互调试 | 按[原生场景示例](examples/native-scenes/README.md)启动弹球或混合介质场景。这条路径使用源码构建的开发宿主，不是 Maven 应用的前置条件。 |

---

<a id="local-build"></a>

## 🛠️ 构建与验证

```text
renderer-api/     场景、帧、光照租约和后端接口
renderer-rtxpt-adapter/   Java 实现、JNI 桥、适配着色器与 Windows 运行时
examples/         原生窗口和 OpenGL 接入示例
tools/            SDK 准备、离线编译与有界构建工具
```

在 Windows 上使用 JDK 25、Python 和仓库内的 Gradle Wrapper。从仓库根目录运行 CPU 检查，构建脚本限制进程树内存为 10 GiB：

```console
python tools/invoke_bounded_build.py --file-path ./gradlew.bat --argument-list check --no-daemon --no-parallel --max-workers=1
```

仓库开发联调可将两个模块安装到 Maven Local。先按[源码构建说明](tools/README.md)准备锁定的 RTXPT 源码和 Windows 工具链，再运行：

```console
python tools/invoke_bounded_build.py --file-path ./gradlew.bat --argument-list publishToMavenLocal --no-daemon --no-parallel --max-workers=1
```

该命令只把两个 `8.0.0` 模块安装到 Maven Local，不发布到 Maven Central。消费方将 `mavenLocal()` 放在 `mavenCentral()` 前即可联调。若要验证可移交的 Maven 仓库布局，运行 `python tools/verify_published_consumer.py`：脚本先发布到 `build/repository`，再让隔离的 Gradle 工程只通过 POM 解析该仓库，并检查运行时闭包和包内制品。发布状态、完整验证和当前未配置的 Central 发布步骤见[贡献指南](CONTRIBUTING.md#发布流程)。

## 📚 文档

- [Java 接入](docs/Java.md)：场景、帧、配置和输出生命周期。
- [API 参考](docs/Java-API-Reference.md)：公开类型与源码。
- [运行时与 JVM 宿主](docs/runtime-distribution.md)：启动宿主和运行时打包。
- [诊断接口](docs/rtxpt-diagnostics.md)：运行状态、执行证据和采集控制。
- [兼容性与升级](docs/COMPATIBILITY.md)：8.0.0 的破坏性变更和迁移方式。

## 🔐 许可证

适配代码采用 [Apache-2.0](LICENSE)。上游组件遵守各自许可证，见[第三方声明](THIRD_PARTY_NOTICES.md)。漏洞报告方式见[安全策略](SECURITY.md)。
