"""Generate/audit the two pinned RTXPT build copies used by binary-only consumers."""
import argparse
import hashlib
from pathlib import Path


def insert(text, anchor, body):
    if text.count(anchor) != 1:
        raise ValueError('Non-unique upstream shader integration anchor: ' + anchor)
    return text.replace(anchor, anchor + body)


def compiler(text):
    text = insert(text, 'const std::string& binarySubfolder)\n    {', '''
        const auto bin = std::filesystem::absolute(donut::app::GetDirectoryWithExecutable());
        if (std::filesystem::is_regular_file(bin / "PrecompiledShaders/player-v1")) {
            GraphicsAPI = device->getGraphicsAPI();
            if (GraphicsAPI != nvrhi::GraphicsAPI::D3D12) return false;
            // Logical names are inputs to the build-time permutation hash, not files to open.
            const auto source = bin / "ShaderDynamic/Source";
            ShadersPath = std::filesystem::absolute(source / "Rtxpt");
            IncludePaths = {source / "External/Donut/Include", source / "External/Rtxdi/Include", source / "External"};
            for (auto& path : IncludePaths) path = std::filesystem::absolute(path);
            ShaderBinariesPath = std::filesystem::absolute(bin / binarySubfolder / donut::app::GetShaderTypeName(GraphicsAPI));
            ShaderCompilerPath.clear();
            return true;
        }''')
    return insert(text, 'std::filesystem::file_time_type lastSourceModified)\n    {', '''
        if (lastSourceModified == std::filesystem::file_time_type::min()) {
            if (!std::filesystem::is_regular_file(compiledFile))
                throw std::runtime_error("Missing packaged shader permutation: " + compiledFile.string());
            return true;
        }''')


def monitor(text):
    text = insert(text, 'DirectoryModifiedMonitor::Register( const std::vector<fs::path> & directories )\n{', '''
    // An immutable binary catalogue has no source tree to poll. Detect it once per registration.
    for (const auto& path : directories) {
        if (path.filename() == "Rtxpt" && path.parent_path().filename() == "Source" &&
            fs::is_regular_file(path.parent_path().parent_path().parent_path() / "PrecompiledShaders/player-v1"))
            return kInvalidHandle - 1;
    }''')
    for method in ('Query', 'ScanNow'):
        text = insert(text, f'DirectoryModifiedMonitor::{method}( Handle handle )\n{{',
                      '\n    if (handle == kInvalidHandle - 1) return fs::file_time_type::min();')
    return text


FILES = {
    'ShaderCompilerUtils.cpp': ('24a915a89a3d3525f74698988d9a754c4e514bac6c42c3accc8279eec2d9f1cd', compiler),
    'DirectoryModifiedMonitor.cpp': ('4c7cbe621d5daf3a591501a2ef4de2016322bc4e2f8b331904b9816b9ed783a7', monitor),
}


if __name__ == '__main__':
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('sdk', type=Path)
    args.add_argument('build', type=Path)
    args.add_argument('--verify', action='store_true')
    args = args.parse_args()
    output = args.build / 'rtrenderer-patches/player-shaders'
    for name, (expected, modify) in FILES.items():
        original = (args.sdk / 'Rtxpt/SampleCommon' / name).read_bytes()
        if hashlib.sha256(original).hexdigest() != expected:
            raise ValueError('Official RTXPT source identity changed: ' + name)
        text = original.decode().replace('\r\n', '\n')
        result = modify(text).replace('\n', '\r\n').encode()
        target = output / name
        if not target.exists() or target.read_bytes() != result:
            if args.verify:
                raise ValueError('Generated binary-only integration differs: ' + name)
            output.mkdir(parents=True, exist_ok=True)
            target.write_bytes(result)
