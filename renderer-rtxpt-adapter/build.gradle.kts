import java.security.MessageDigest
import java.util.HexFormat
import java.util.zip.ZipFile
import org.gradle.api.tasks.bundling.Zip

plugins { `java-library` }
description = "External consumer bridge to unmodified NVIDIA RTXPT."
dependencies {
    implementation("it.unimi.dsi:fastutil:8.5.19")
    api(project(":renderer-api"))
    val lwjgl = rootProject.providers.gradleProperty("lwjgl_version").getOrElse("3.4.3")
    listOf("lwjgl", "lwjgl-vulkan", "lwjgl-shaderc", "lwjgl-glfw", "lwjgl-opengl").forEach {
        testImplementation("org.lwjgl:$it:$lwjgl")
    }
    listOf("lwjgl", "lwjgl-shaderc", "lwjgl-glfw", "lwjgl-opengl").forEach {
        testRuntimeOnly("org.lwjgl:$it:$lwjgl:natives-windows")
    }
}
java { toolchain { languageVersion = JavaLanguageVersion.of(25) }; withSourcesJar(); withJavadocJar() }
sourceSets.named("test") {
    java.srcDir(rootProject.file("examples/native-lighting-opengl"))
    java.srcDir(rootProject.file("examples/native-scenes/src/main/java"))
}
tasks.withType<JavaCompile>().configureEach { options.encoding = "UTF-8" }
tasks.withType<Test>().configureEach { failOnNoDiscoveredTests = false }
tasks.withType<JavaExec>().configureEach {
    workingDir(rootProject.projectDir)
    jvmArgs("-Xmx512m", "-XX:-UseJVMCICompiler", "--enable-native-access=ALL-UNNAMED")
    systemProperties(System.getProperties().stringPropertyNames().filter {
        it.startsWith("top.ceroxe.rt.rtxpt.")
    }.associateWith(System::getProperty))
}
val cpuTests = listOf(
    "RtxptSceneTableSelfTest", "RtxptApiSurfaceSelfTest",
    "RtxptAdapterSelfTest", "RtxptPacketPoolSelfTest", "RtxptLightMapSelfTest",
    "NativeLightingStyleSelfTest", "RtxptRuntimeBundleSelfTest", "RtxptApplicationDataSelfTest",
    "RtxptBoundaryDiagnosticsSelfTest", "RtxptBudgetContractSelfTest", "RtxptDynamicResourcesSelfTest",
    "RtxptHighFramerateResourcesSelfTest", "RtxptGeometryInheritanceSelfTest", "RtxptLocalPreparationSelfTest",
    "RtxptNativeLightingCompactContractSelfTest", "RtxptNativeLightingDiffuseContractSelfTest", "RtxptNativeLightingProjectionSelfTest",
    "RtxptLocalContourContractSelfTest",
    "RtxptRetainedDependencySelfTest", "RtxptAnalyticTransportSelfTest", "RtxptMaterialLifetimeSelfTest",
    "RtxptVisibleSurfaceShadowSelfTest",
    "RtxptMeshDefinitionLifetimeSelfTest")
cpuTests.forEach { name ->
    tasks.register<JavaExec>(name.replaceFirstChar { it.lowercase() }) {
        group = "verification"
        dependsOn(tasks.testClasses)
        classpath = files(sourceSets.test.get().output, sourceSets.main.get().output, configurations.testCompileClasspath)
        mainClass.set("top.ceroxe.rt.renderer.rtxpt.$name")
    }
}
tasks.named("check") { dependsOn(cpuTests.map { it.replaceFirstChar { c -> c.lowercase() } }) }
val nativeSceneDefaults = tasks.register<JavaExec>("nativeSceneDefaultsSelfTest") {
    group = "verification"
    dependsOn(tasks.testClasses)
    classpath = files(sourceSets.test.get().output, sourceSets.main.get().output, configurations.testCompileClasspath)
    mainClass.set("top.ceroxe.rt.renderer.rtxpt.examples.NativeSceneDefaultsSelfTest")
}
tasks.named("check") { dependsOn(nativeSceneDefaults) }
// Explicit hardware opt-in; ordinary check never opens a graphical session.
tasks.register<Exec>("rtxptOfficialSessionNativeSelfTest") {
    group = "verification"
    description = "Verify original RTXPT execution and unavailable adapter capabilities in a real official session"
    dependsOn("rtxptReleaseValidationClasspath", "buildPrecompiledRuntime")
    workingDir(rootProject.projectDir)
    commandLine("python", "-X", "utf8", "tools/invoke_rtxpt_host.py",
        "--main-class", "top.ceroxe.rt.renderer.rtxpt.RtxptOfficialSessionNativeSelfTest")
}
listOf("RtxptLightingResetNativeSelfTest", "RtxptLightingReentryNativeSelfTest", "RtxptLightingReservationNativeSelfTest").forEach { name ->
    tasks.register<Exec>(name.replaceFirstChar { it.lowercase() }) {
        group = "verification"
        description = "Verify the lighting lifecycle on the GPU: $name"
        dependsOn("rtxptReleaseValidationClasspath", "buildPrecompiledRuntime")
        workingDir(rootProject.projectDir)
        commandLine("python", "-X", "utf8", "tools/invoke_rtxpt_host.py",
            "--main-class", "top.ceroxe.rt.renderer.rtxpt.$name")
    }
}
tasks.register<Exec>("rtxptOpticalTriangleEmitterNativeSelfTest") {
    group = "verification"
    description = "Verify finite optical flux, source replacement, blocker coverage and removal on the GPU"
    dependsOn("rtxptReleaseValidationClasspath", "buildPrecompiledRuntime")
    workingDir(rootProject.projectDir)
    environment("RTR_RTXPT_BACKGROUND_WINDOW", "1")
    environment("RTR_RTXPT_REQUIRE_PRECOMPILED", "1")
    commandLine("python", "-X", "utf8", "tools/invoke_rtxpt_host.py",
        "--main-class", "top.ceroxe.rt.renderer.rtxpt.RtxptOpticalTriangleEmitterNativeSelfTest",
        "--application-arguments", layout.buildDirectory.dir("reports/optical-triangle-emitter").get().asFile.absolutePath)
}
tasks.register<Exec>("rtxptDirectionalThinReceiverNativeSelfTest") {
    group = "verification"
    description = "Verify directional flux reaches a receiver missed by the coarse guide"
    dependsOn("rtxptReleaseValidationClasspath", "buildPrecompiledRuntime")
    workingDir(rootProject.projectDir)
    environment("RTR_RTXPT_BACKGROUND_WINDOW", "1")
    environment("RTR_RTXPT_REQUIRE_PRECOMPILED", "1")
    commandLine("python", "-X", "utf8", "tools/invoke_rtxpt_host.py",
        "--main-class", "top.ceroxe.rt.renderer.rtxpt.RtxptOpticalTriangleEmitterNativeSelfTest",
        "--application-arguments", layout.buildDirectory.dir("reports/optical-directional-thin").get().asFile.absolutePath, "--directional-thin")
}
tasks.register<Exec>("rtxptDielectricEnvironmentNativeSelfTest") {
    group = "verification"
    description = "Verify oblique dielectric transport with a replaced and cleared environment map"
    dependsOn("rtxptReleaseValidationClasspath", "buildPrecompiledRuntime")
    workingDir(rootProject.projectDir)
    environment("RTR_RTXPT_BACKGROUND_WINDOW", "1")
    environment("RTR_RTXPT_REQUIRE_PRECOMPILED", "1")
    commandLine("python", "-X", "utf8", "tools/invoke_rtxpt_host.py",
        "--main-class", "top.ceroxe.rt.renderer.rtxpt.RtxptDielectricTransportNativeSelfTest",
        "--application-arguments", "bridge-environment", layout.buildDirectory.dir("reports/dielectric-environment").get().asFile.absolutePath)
}
val runtimeRoot = rootProject.layout.buildDirectory.dir("upstream-rtxpt/runtime/rtxpt_v.1.9.0_binaries")
val buildBridge = tasks.register<Exec>("buildRtxptBridge") {
    group = "build"
    workingDir(rootProject.projectDir)
    inputs.files(
        rootProject.fileTree("renderer-rtxpt-adapter/src/main/cpp") {
            include("**/*.cpp", "**/*.h", "**/*.inl", "**/*.manifest", "CMakeLists.txt")
        },
        rootProject.file("build/upstream-rtxpt/source-manifest.json"),
        rootProject.file("tools/build_rtxpt_bridge.py"),
        rootProject.file("tools/build_rtxpt_upstream.py"),
        rootProject.file("tools/assert_rtxpt_upstream.py"),
        rootProject.file("tools/assert_rtxpt_authorized_patches.py"),
        rootProject.file("tools/invoke_bounded_build.py"),
        rootProject.file("tools/windows_job.py"),
        rootProject.file("tools/RtxptBridgeProject.cmake"),
        rootProject.file("tools/RtxptProgressPatch.cmake"),
        rootProject.file("tools/patches/progress-noninteractive.patch"),
        rootProject.file("tools/RtxptOfflinePatch.cmake"),
        rootProject.file("tools/RtxptPipelineCachePatch.cmake"),
        rootProject.file("tools/patches/streamline-offline-preferences.patch"),
        rootProject.file("tools/patches/runtime-root-lookup.patch"),
        rootProject.file("tools/patches/runtime-root-lookup.json"),
        rootProject.file("tools/patches/embedded-window.json"),
        rootProject.file("tools/patches/embedded-window.patch")
    )
    inputs.property("releaseDxilDebug", "stripped")
    inputs.files(rootProject.file("tools/RtxptPackagedShaders.cmake"), rootProject.file("tools/PackagedShaderVariants.py"))
    inputs.file(layout.projectDirectory.file("src/main/cpp/rtxpt_d3d12_upload_maintenance.inl"))
    inputs.file(layout.projectDirectory.file("src/main/cpp/rtxpt_mesh_archive.inl"))
    outputs.files(runtimeRoot.map { it.file("bin/rtrenderer_rtxpt.dll") }, runtimeRoot.map { it.file("bin/rtrenderer_jvm_host.exe") })
    inputs.file(rootProject.file("tools/patches/streamline-offline-preferences.json"))
    inputs.files(rootProject.file("tools/patches/streamline-offline-device.patch"), rootProject.file("tools/patches/streamline-offline-device.json"))
    val arguments = mutableListOf("python", "-X", "utf8", "tools/build_rtxpt_bridge.py")
    providers.gradleProperty("cmakeExecutable").orNull?.let { arguments += listOf("--cmake-executable", it) }
    commandLine(arguments)
}
val buildAdapterShaders = tasks.register<Exec>("buildAdapterShaders") {
    group = "build"
    dependsOn(buildBridge)
    workingDir(rootProject.projectDir)
    // Standalone and composite builds share this directory. Gradle can delete an
    // output created under another root's history before ShaderMake sees it.
    doNotTrackState("ShaderMake owns the shared adapter blobs and incremental signatures")
    commandLine("python", "-X", "utf8", "tools/build_adapter_shaders.py")
}
val dxcCompiler = rootProject.file("build/toolchain/dxc-1.10.2611/bin/x64/dxc.exe")
val dxcLibraries = listOf("dxcompiler.dll", "dxil.dll").map {
    rootProject.file("build/toolchain/dxc-1.10.2611/bin/x64/$it")
}
val buildPrecompiledRuntime = tasks.register<Exec>("buildPrecompiledRuntime") {
    group = "build"
    dependsOn(buildAdapterShaders)
    workingDir(rootProject.projectDir)
    inputs.file(rootProject.file("tools/Build-PrecompiledRuntime.py"))
    inputs.property("releaseDxilDebug", "stripped")
    inputs.file(rootProject.file("tools/rtxpt-precompiled-commands.json"))
    inputs.file(rootProject.layout.buildDirectory.file("upstream-rtxpt/source-manifest.json"))
    inputs.files(dxcCompiler, dxcLibraries)
    outputs.dir(runtimeRoot.map { it.dir("bin/PrecompiledShaders") })
    commandLine(providers.gradleProperty("pythonExecutable").getOrElse("python"),
        "tools/Build-PrecompiledRuntime.py", "--runtime", runtimeRoot.get().dir("bin").asFile.absolutePath,
        "--sdk", rootProject.file("build/upstream-rtxpt/source").absolutePath,
        "--compiler", dxcCompiler.absolutePath,
        "--output", rootProject.file("build/reports/precompiled-runtime").absolutePath)
}
// These are runtime support assets, not the upstream demonstration scenes.
val proceduralSkyAssets = listOf(
    "Assets/StandaloneTextures/RGBANoiseMedium.png",
    "Assets/StandaloneTextures/q2rtx_env/clouds.dds",
    "Assets/StandaloneTextures/q2rtx_env/inscatter_earth.dds",
    "Assets/StandaloneTextures/q2rtx_env/irradiance_earth.dds",
    "Assets/StandaloneTextures/q2rtx_env/transmittance_earth.dds"
)
val coreRuntimeAssets = listOf(
    "Assets/Fonts/**",
    "Assets/loading_splash.png", "Assets/ArtLicenses.txt"
) + proceduralSkyAssets
val coreRuntimeFiles = listOf(
    "bin/rtrenderer_rtxpt.dll",
    "bin/NRD.dll", "bin/omm-lib.dll",
    "bin/nvngx_dlss.dll", "bin/nvngx_dlssd.dll", "bin/nvngx_dlssg.dll",
    "bin/sl.common.dll", "bin/sl.interposer.dll", "bin/sl.pcl.dll",
    "bin/sl.reflex.dll", "bin/sl.dlss.dll", "bin/sl.dlss_d.dll", "bin/sl.dlss_g.dll",
    "bin/D3D12/**", "bin/ShaderPrecompiled/**", "bin/AdapterShaders/**",
    "bin/PrecompiledShaders/**"
)
val playerShaderMarker = layout.buildDirectory.file("player-shader-layout/player-v1")
val preparePlayerShaderMarker = tasks.register("preparePlayerShaderMarker") {
    outputs.file(playerShaderMarker)
    doLast {
        val marker = playerShaderMarker.get().asFile
        marker.parentFile.mkdirs()
        marker.writeText("1\n", Charsets.US_ASCII)
    }
}
val coreRuntimeLayout = layout.buildDirectory.dir("core-runtime-layout")
val prepareCoreRuntimeLayout = tasks.register("prepareCoreRuntimeLayout") {
    outputs.dir(coreRuntimeLayout)
    doLast {
        // The unchanged sample enumerates this directory during initialization.
        // Preserve the empty directory, without any demonstration HDR textures.
        coreRuntimeLayout.get().dir("Assets/EnvironmentMaps").asFile.mkdirs()
    }
}
// Publish only the precompiled player runtime; development inputs stay in the local build tree.
val preparedRuntime = providers.gradleProperty("preparedRtxptRuntime").map { rootProject.file(it) }
val packageSource = preparedRuntime.orElse(runtimeRoot.map { it.asFile })
val runtimeArchive = tasks.register<Zip>("packageRtxptRuntime") {
    group = "build"
    // GPU binaries and textures are already encoded. Avoid serial deflation
    // of the runtime on every bridge release; contents stay identical.
    entryCompression = org.gradle.api.tasks.bundling.ZipEntryCompression.STORED
    dependsOn(prepareCoreRuntimeLayout, preparePlayerShaderMarker)
    if (!preparedRuntime.isPresent) dependsOn(buildPrecompiledRuntime)
    archiveFileName.set("rtxpt-runtime.zip")
    destinationDirectory.set(layout.buildDirectory.dir("native-package"))
    from(packageSource) {
        (coreRuntimeFiles + coreRuntimeAssets).forEach { include(it) }
        exclude("**/*.pdb", "**/*.signature", "bin/Rtxpt.exe", "bin/IntroSample.exe",
            "bin/PrecompiledShaders/player-v1", "bin/PrecompiledShaders/sources.tsv")
    }
    from(playerShaderMarker) { into("bin/PrecompiledShaders") }
    from(coreRuntimeLayout) { includeEmptyDirs = true }
    doFirst {
        val root = packageSource.get()
        val bin = root.resolve("bin")
        listOf("rtrenderer_rtxpt.dll", "NRD.dll", "omm-lib.dll", "sl.interposer.dll", "D3D12/D3D12Core.dll",
            "PrecompiledShaders/index.tsv", "PrecompiledShaders/globals.txt").forEach {
            check(bin.resolve(it).isFile) { "Missing upstream runtime input: $it" }
        }
        check(bin.resolve("ShaderPrecompiled/Rtxpt").isDirectory)
        check(bin.resolve("PrecompiledShaders/blobs").listFiles()?.any { it.isFile } == true) {
            "Missing precompiled shader payloads"
        }
        val developmentRuntime = !bin.resolve("PrecompiledShaders/player-v1").isFile
        if (developmentRuntime) {
            listOf("rtrenderer_jvm_host.exe", "PrecompiledShaders/sources.tsv",
                "ShaderDynamic/Tools/d3d12/x64/dxc.exe",
                "ShaderDynamic/Source/Rtxpt/PathTracer/PathTracer.hlsli").forEach {
                check(bin.resolve(it).isFile) { "Missing development runtime input: $it" }
            }
        }
        rootProject.file("renderer-rtxpt-adapter/src/main/cpp/AdapterShaders.cfg").readLines().forEach { line ->
            Regex("^\\s*(Rtr\\w+)\\.hlsl\\s").find(line)?.let { shader ->
                check(bin.resolve("AdapterShaders/app/ProcessingPasses/" + shader.groupValues[1] + ".bin").let { it.isFile && it.length() > 0 }) {
                    "Missing compiled adapter shader: ${shader.groupValues[1]}"
                }
            }
        }
        check(root.resolve("Assets").isDirectory)
    }
    doLast {
        ZipFile(archiveFile.get().asFile).use { zip ->
            check(zip.getEntry("Assets/EnvironmentMaps/")?.isDirectory == true) {
                "The original runtime requires an empty EnvironmentMaps directory"
            }
            val entries = zip.entries().asSequence().filterNot { it.isDirectory }.toList()
            check(zip.getEntry("bin/PrecompiledShaders/player-v1") != null) {
                "Player runtime layout marker is missing"
            }
            check(entries.none { entry ->
                val name = entry.name.lowercase()
                name.endsWith(".exe") || name.endsWith(".bat") || name.endsWith(".cmd")
                    || name.endsWith(".hlsl") || name.endsWith(".hlsli") || name.endsWith(".glsl")
                    || name.endsWith(".fsh") || name.endsWith(".vsh") || name.endsWith(".comp")
                    || name.endsWith(".vert") || name.endsWith(".frag") || name.endsWith(".slang")
                    || name.startsWith("bin/ShaderDynamic/Source/") || name.contains("/ShaderDynamic/Tools/")
                    || name == "bin/PrecompiledShaders/sources.tsv"
            }) { "Development files must not enter the player runtime" }
            check(entries.none { it.name.startsWith("Assets/Models/")
                || it.name.startsWith("Assets/Materials/")
                || it.name.startsWith("Assets/EnvironmentMaps/")
                || (it.name.startsWith("Assets/StandaloneTextures/") && it.name !in proceduralSkyAssets)
                || it.name.startsWith("Assets/SampleGame/")
                || it.name.endsWith(".scene.json")
                || it.name.endsWith(".pdb")
                || it.name.endsWith("/dxcompiler.dll")
                || it.name.endsWith("/dxil.dll") }) {
                "Demonstration assets must not enter the core renderer runtime"
            }
            check(entries.sumOf { it.size } <= 512L * 1024 * 1024) {
                "Core runtime exceeds 512 MiB; review the package manifest instead of bundling sample assets"
            }
        }
    }
}
// Explicit opt-in only: neither jar nor publication depends on this archive.
tasks.register<Zip>("packageRtxptExampleAssets") {
    group = "distribution"
    description = "Package optional upstream demonstration scenes and their assets"
    entryCompression = org.gradle.api.tasks.bundling.ZipEntryCompression.STORED
    archiveFileName.set("rtxpt-example-assets.zip")
    destinationDirectory.set(layout.buildDirectory.dir("example-package"))
    from(runtimeRoot) {
        include("Assets/**")
        coreRuntimeAssets.forEach { exclude(it) }
    }
    from(runtimeRoot) { include("Assets/ArtLicenses.txt") }
}
val runtimeDigest = tasks.register("hashRtxptRuntime") {
    dependsOn(runtimeArchive)
    val archive = runtimeArchive.flatMap { it.archiveFile }
    val output = layout.buildDirectory.file("native-package/rtxpt-runtime.sha256")
    val manifest = layout.buildDirectory.file("native-package/rtxpt-runtime.files.sha256")
    inputs.file(archive); outputs.files(output, manifest)
    doLast {
        val digest = MessageDigest.getInstance("SHA-256")
        archive.get().asFile.inputStream().use { stream ->
            val bytes = ByteArray(65536)
            while (true) { val count = stream.read(bytes); if (count < 0) break; digest.update(bytes, 0, count) }
        }
        output.get().asFile.writeText(HexFormat.of().formatHex(digest.digest()) + "\n", Charsets.US_ASCII)
        val lines = ZipFile(archive.get().asFile).use { zip ->
            zip.entries().asSequence().filterNot { it.isDirectory }.map { entry ->
                val hash = MessageDigest.getInstance("SHA-256")
                zip.getInputStream(entry).use { input ->
                    val buffer = ByteArray(65536)
                    while (true) { val count = input.read(buffer); if (count < 0) break; if (count > 0) hash.update(buffer, 0, count) }
                }
                HexFormat.of().formatHex(hash.digest()) + "  " + entry.name
            }.sorted().joinToString("\n", postfix = "\n")
        }
        manifest.get().asFile.writeText(lines, Charsets.US_ASCII)
    }
}
tasks.named<Jar>("jar") {
    manifest.attributes["Rtr-Player-Shader-Layout"] = "1"
    // Store the nested runtime without a multi-gigabyte deflate pass.
    entryCompression = org.gradle.api.tasks.bundling.ZipEntryCompression.STORED
    dependsOn(runtimeDigest)
    from(layout.buildDirectory.dir("native-package")) {
        include("rtxpt-runtime.zip", "rtxpt-runtime.sha256", "rtxpt-runtime.files.sha256")
        into("META-INF/native/windows-x86_64")
    }
}
tasks.register("rtxptReleaseValidationClasspath") {
    dependsOn(tasks.testClasses)
    doLast {
        rootProject.file("build/renderer-validation-classpath.txt").writeText(
            files(sourceSets.test.get().output, sourceSets.main.get().output, configurations.testRuntimeClasspath).asPath,
            Charsets.UTF_8)
    }
}
