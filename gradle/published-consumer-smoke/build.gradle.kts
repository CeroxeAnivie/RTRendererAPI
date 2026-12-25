plugins { java }
val rendererVersion = providers.gradleProperty("rendererVersion").get()
dependencies { implementation("top.ceroxe.rt:renderer-rtxpt-adapter:"+rendererVersion) }
java { toolchain { languageVersion = JavaLanguageVersion.of(25) } }
tasks.withType<JavaCompile>().configureEach { options.encoding="UTF-8"; options.release=25; options.compilerArgs.addAll(listOf("-Xlint:all","-Werror")) }
val verifyPublishedRuntimeClasspath = tasks.register("verifyPublishedRuntimeClasspath") {
    doLast {
        val modules=configurations.runtimeClasspath.get().incoming.resolutionResult.allComponents.mapNotNull { it.moduleVersion }.map { it.group+":"+it.name+":"+it.version }.toSet()
        check(setOf("top.ceroxe.rt:renderer-api:"+rendererVersion,"top.ceroxe.rt:renderer-rtxpt-adapter:"+rendererVersion).all(modules::contains))
        check(modules.none { it.startsWith("top.ceroxe.rt:renderer-core:")||it.startsWith("top.ceroxe.rt:renderer-nvidia:") })
        val artifacts = configurations.runtimeClasspath.get().resolvedConfiguration.resolvedArtifacts
        val api = artifacts.single { it.moduleVersion.id.group == "top.ceroxe.rt" && it.name == "renderer-api" }
        val provider = artifacts.single { it.moduleVersion.id.group == "top.ceroxe.rt" && it.name == "renderer-rtxpt-adapter" }
        check(api.file.extension == "jar" && provider.file.extension == "jar")
        check(provider.file.name == "renderer-rtxpt-adapter-$rendererVersion.jar")
    }
}
val verifyPublishedApiRuntime = tasks.register<JavaExec>("verifyPublishedApiRuntime") {
    dependsOn(tasks.classes,verifyPublishedRuntimeClasspath)
    classpath=sourceSets.main.get().runtimeClasspath
    mainClass.set("consumer.PublishedApiRuntimeSelfTest")
    jvmArgs("-Xmx512m","-Dfile.encoding=UTF-8")
    args(layout.buildDirectory.file("published-runtime-bin.txt").get().asFile.absolutePath)
    providers.gradleProperty("runtimeCache").orNull?.let { systemProperty("top.ceroxe.rt.rtxpt.cache",it) }
}
tasks.named("check") { dependsOn(verifyPublishedApiRuntime) }

tasks.register("preparePublishedRendererSmoke") {
    group = "verification"
    dependsOn(verifyPublishedApiRuntime)
    doLast {
        layout.buildDirectory.file("published-runtime-classpath.txt").get().asFile.writeText(
            sourceSets.main.get().runtimeClasspath.asPath, Charsets.UTF_8)
    }
}
