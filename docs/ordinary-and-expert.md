# 普通接入与专家控制

普通消费者依赖 `renderer-rtxpt-adapter`，从[标准 JVM 宿主](runtime-distribution.md)启动，用场景事务和帧请求提交实际输入。资源、上传、加速结构与原生渲染生命周期交给 provider 和上游实现。

## 选择执行入口

- 完整原生场景使用 `Renderer`；严格官方输运显式调用 `RtxptRenderers.openOfficial`。
- 解析 beauty 显式调用 `RtxptRenderers.openAnalytic`，配置从 `analyticConfiguration()` 开始。该路线与官方入口并存，由消费方创建会话时选择。
- 独立光照使用 `RtxptRenderers` 的 NativeLighting 入口，并按共享输出租约完成 GPU 消费和合成。
- NativeLighting／Sparse 是独立外桥能力，其语义以公开计划、输入和输出契约为准。

## 专家配置

通过 `RendererConfig` 设置原生 feature、公开质量字段及资产字节准入预算。特殊纹理采样、仿射变换、法线贴图和同步行为必须满足接口支持范围。

共享输出使用 ready/completion fence 与 lease；不得在 GPU 消费完成前回收。诊断按需选择 OFF、SUMMARY 或 DEEP，读取范围与线程要求见[诊断](rtxpt-diagnostics.md)。

曝光使用 `RtxptAccess.exposureState()` 和 `setExposureOffset()`；呈现状态使用 `presentationState()`。FG 请求、激活与最终呈现帧数分别解释。

## 设置何时生效

| 生效范围 | 设置与入口 |
| --- | --- |
| 同一会话 | `SceneTransaction` 更新材质、纹理、实例和光源。`RenderFrameRequest` 更新相机、环境、距离雾及瞬态几何。RTXPT 可通过 `RtxptAccess.setExposureOffset()` 调整曝光补偿。 |
| 同一有限光照会话 | `NativeLightingControl.nativeLightingPlan()` 替换输出信号、网格尺寸、采样、光照风格和方向光。新计划随之后的提交生效。GI 重建通过 `lightingReconstruction()` 和 `lightingReconstructionScale()` 调整，DLSS RR 需要材质已应用的漫射输出。`SparseLightingControl.apply()` 在场景事务中增删局部光源。 |
| 新建渲染会话 | 通过 `RendererConfig` 选择完整路径追踪的采样、反弹次数、降噪、帧重建、帧生成、低延迟、光线重排、缓存和资产预算。切换 provider、原生或解析 beauty 路线也需要新会话。调用方可在同一 JVM 退役旧会话后创建新会话。 |

使用共享输出时，先完成 GPU 消费并归还对应租约，再关闭旧会话。更换已经载入的本机库需要重启 JVM。

8.0.0 不提供旧 Vulkan 组合器、自动场景路由、私有 shader ABI 或内部资源池探针。详见[Java 指南](Java.md)与[兼容性](COMPATIBILITY.md)。
