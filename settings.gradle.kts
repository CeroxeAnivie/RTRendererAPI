pluginManagement {
    repositories {
        gradlePluginPortal()
        mavenCentral()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        mavenCentral()
    }
}

rootProject.name = "RTRendererAPI"

// The public contracts and the external upstream bridge are the complete runtime.
include("renderer-api")
include("renderer-rtxpt-adapter")
