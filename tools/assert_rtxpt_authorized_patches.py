"""Audit authorized build-side variants while keeping the official source read-only."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

from assert_rtxpt_upstream import REPO_ROOT

CONTRACTS = (
    dict(name='progress-noninteractive', source='Rtxpt/SampleCommon/SampleCommon.cpp',
         original='fe2d1d29021ca6506707a3ea8749ffa37c6d33491fc321e045a16a84bc3742e0',
         patch='progress-noninteractive.patch', patch_normalized='5b106cc260223f7fd8b2addc21bd25d757e9b546fca1bc2054552ce86a417684',
         anchor='int ProgressBarStart(const char * windowText)\r\n{\r\n',
         insertion='    if (HelpersIsNonInteractive())\r\n        return -1;\r\n\r\n',
         file='SampleCommon.cpp', target='RtxptCore', scope='interactiveBodyByteIdentical', hunks=1),
    dict(name='streamline-offline-preferences', source='External/Donut/src/app/streamline/StreamlineIntegration.cpp',
         original='60b6756523e5e16a4d08e5b9842a99050048af1340008fbdf338c92377299929',
         patch='streamline-offline-preferences.patch', patch_normalized='4f245f8fb11e7f0d1b28601040d64cc28fbcf06a749321fad1cf5b3993c9163c',
         contract='streamline-offline-preferences.json', contract_normalized='f9df44b2ca8ebf126c1ed24d1888b793f27c4d0315ad9a48f866939986a5e876',
         file='StreamlineIntegration.cpp', target='donut_app', scope='networkLifecycleOnly', hunks=10),
    dict(name='streamline-offline-device', directory='streamline-offline-preferences', manifest_file='device-manifest.json',
         source='External/Donut/src/app/dx12/DeviceManager_DX12.cpp',
         original='039d933d45ae5fe83a1e67e77fdf826198528f6061a8fcd3258a50359d395193',
         patch='streamline-offline-device.patch', patch_normalized='516ad4e6f66310dcc7ec2bd722fe6ea7fc517ae9c6df9b818f62297fb191d8ad',
         contract='streamline-offline-device.json', contract_normalized='9039d3e202e7a3f69fa6bceeb6d7e787dc2da96b53d387809ac41426ebca0653',
         file='DeviceManager_DX12.cpp', target='donut_app', scope='networkLifecycleOnly', hunks=1),
    dict(name='runtime-root-lookup', directory='runtime-root-lookup', manifest_file='runtime-root-manifest.json',
         source='External/Donut/src/app/ApplicationBase.cpp',
         original='f0c32e67aa3ec7c263a0d0248581a0213e0e47a9be9edcc57bc0721cd55bb9fb',
         patch='runtime-root-lookup.patch', patch_normalized='fb550994ff1ea498d5ae899496f2917e07e0fe826c80e6d912456cc1a3578dbb',
         contract='runtime-root-lookup.json', contract_normalized='f0b1a8f8da28e8d3e9ac3efb70fde6c7e49f07b5a85a0a4fe2c4197be0a85390',
         file='ApplicationBase.cpp', target='donut_app', scope='runtimeDirectoryOnly', hunks=2),
    dict(name='embedded-window', source='External/Donut/src/app/DeviceManager.cpp',
         original='2c80c3a189c077be6a48e429e84702b16ebf09f008f44904aa81869ed88805e6',
         patch='embedded-window.patch', patch_normalized='32f82fa9344a2a8b8bfb407cc7443953ec4fc504a292dedcf300d7ba9d03a855',
         contract='embedded-window.json', contract_normalized='a202da41dbaa8760e587504b82f3fe0249a7e5bab38042faf57df93e543596d6',
         file='DeviceManager.cpp', target='donut_app', scope='windowVisibilityOnly', hunks=3),
)

PIPELINE_ORIGINALS = {
    'd3d12-backend.h': 'a382af4bdbf07f43467485c5dd6376f08eabcb67132d3ebd6cd2f37bbea365b8',
    'd3d12-device.cpp': '47c4083ffd390837f3067e0e13b5cc8e609ab26c89c6a58a448954b83772ef86',
    'd3d12-resource-bindings.cpp': '9d2474b6278f118e60548bc94e833228e7da29ab779517016b1c87cfcfa81016',
    'd3d12-compute.cpp': '88c84e99061fd372756342fa692b10c799f99dcd1249973a328914bf182e1f1f',
    'd3d12-upload.cpp': 'd0ec7da676a521feef8baffd62759d7534fad1389c19ec9dd5ad41c2aaa0c603',
}
PIPELINE_VARIANTS = {
    'd3d12-backend.h': '0a43bd05cefa06771ddd1d9eff54cb4c7b4696281991f7c6b855c189d946b65d',
    'd3d12-device.cpp': '17d4f1ee0a74e5cc457c676ddf32524b2b8fd14d992a992acce223dc34f3ba3e',
    'd3d12-resource-bindings.cpp': '8397b8364ab2a07aaaf63224d33f304b2dc8c8835575382d82bfdc41d81404cd',
    'd3d12-compute.cpp': '8024f59498fb77fc5baf13e978a0bf889be59f38a00b2a3c045ca2b2cf009f46',
    'd3d12-upload.cpp': '3dde9a8ddacce44741238125fa25dec29cd8499a85a72a389650ceb436f87e07',
}
PLAYER_SHADERS = {
    'DirectoryModifiedMonitor.cpp': 'd1b40096e02d94a93b1d113e9cf6b3fa061d2f383cf2eae587e69d3c42b69695',
    'ShaderCompilerUtils.cpp': '0fd414f3e9b65c2a8d3cc30db2fd92ec43d30a73a47849fb66e6e52de9d02f4c',
}


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def normalized_text(path):
    return path.read_bytes().decode('utf-8-sig').replace('\r\n', '\n')


def normalized_sha(text):
    return hashlib.sha256(text.encode('utf-8')).hexdigest()


def same_path(actual, expected):
    if not Path(actual).is_absolute() or Path(actual).resolve() != expected.resolve():
        raise ValueError(f'Authorized patch path mismatch: {actual}')


def assert_rtxpt_authorized_patches(sdk_root='build/upstream-rtxpt/source', build_root='build/upstream-rtxpt/native',
                                   require_generated=False):
    sdk = (REPO_ROOT / sdk_root).resolve(strict=True)
    build = (REPO_ROOT / build_root).resolve()
    results = []
    for contract in CONTRACTS:
        source = sdk / contract['source']
        source_hash = sha256(source)
        if source_hash != contract['original']:
            raise ValueError(f"Authorized patch official source identity differs: {source}")
        patch = Path(__file__).resolve().parent / 'patches' / contract['patch']
        patch_text = normalized_text(patch)
        if normalized_sha(patch_text) != contract['patch_normalized']:
            raise ValueError(f'Authorized patch text differs: {patch}')
        if len(re.findall(r'(?m)^@@ ', patch_text)) != contract['hunks']:
            raise ValueError('Authorized variant patch hunk count differs.')
        # C++ sources and generated variants must preserve their official CRLF bytes.
        content = source.read_bytes().decode('utf-8')
        operations = [(contract['anchor'], contract['insertion'])] if 'anchor' in contract else []
        source_contract = None
        if 'contract' in contract:
            contract_path = Path(__file__).resolve().parent / 'patches' / contract['contract']
            contract_text = normalized_text(contract_path)
            if normalized_sha(contract_text) != contract['contract_normalized']:
                raise ValueError('Authorized insertion contract differs.')
            source_contract = json.loads(contract_text)
            if (source_contract.get('format') not in ('rtr-authorized-network-variant-v1', 'rtr-authorized-embedded-variant-v1')
                    or source_contract.get('source') != contract['source']
                    or source_contract.get('officialSha256') != source_hash):
                raise ValueError('Authorized insertion contract source differs.')
            operations = [(op['anchor'].replace('\n', '\r\n'), op['insertion'].replace('\n', '\r\n'))
                          for op in source_contract['operations']]
            if len(operations) != contract['hunks']:
                raise ValueError('Authorized insertion count differs.')
        expected = content
        for anchor, insertion in operations:
            if expected.count(anchor) != 1:
                raise ValueError(f'Authorized insertion anchor is not unique: {source}')
            before = expected
            expected = before.replace(anchor, anchor + insertion)
            if expected.replace(anchor + insertion, anchor) != before:
                raise ValueError('Authorized variant is not reversible.')
        variant_hash = hashlib.sha256(expected.encode('utf-8')).hexdigest()
        directory_name = contract.get('directory', contract['name'])
        directory = build / 'rtrenderer-patches' / directory_name
        variant = directory / contract['file']
        if require_generated:
            manifest_path = directory / contract.get('manifest_file', 'manifest.json')
            manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
            same_path(manifest['officialSource'], source)
            same_path(manifest['variantSource'], variant)
            same_path(manifest['patch'], patch)
            if (manifest.get('officialSha256') != source_hash or manifest.get('variantSha256') != variant_hash
                    or manifest.get('patchSha256') != sha256(patch)):
                raise ValueError(f"Authorized variant manifest hash differs: {contract['name']}")
            if (manifest.get('target') != contract['target'] or manifest.get('officialFileVariants') != 1
                    or manifest.get('replacedTargetSources') != 1 or manifest.get('hunks') != contract['hunks']
                    or manifest.get('officialExportUnmodified') is not True or manifest.get(contract['scope']) is not True):
                raise ValueError(f"Authorized variant scope differs: {contract['name']}")
            if source_contract and source_contract['format'] == 'rtr-authorized-network-variant-v1':
                if (manifest.get('localFeatureSelectionUnmodified') is not True
                        or manifest.get('guaranteesNoNetwork') is not False
                        or manifest.get('disabledSessionBypassesInitialization') is not True
                        or manifest.get('contractNormalizedSha256') != contract['contract_normalized']):
                    raise ValueError('Offline-preferences audit must retain local features and disclose mandatory-OTA boundary.')
            if variant.read_bytes() != expected.encode('utf-8'):
                raise ValueError(f'Generated variant contains unauthorized changes: {variant}')
        results.append(dict(Name=contract['name'], Target=contract['target'], OriginalSha256=source_hash,
                            VariantSha256=variant_hash, GeneratedVerified=require_generated))

    if require_generated:
        manifests = list((build / 'rtrenderer-patches').rglob('*manifest.json'))
        subprocess_result = subprocess.run(
            [sys.executable, str(Path(__file__).with_name('PackagedShaderVariants.py')), str(sdk), str(build), '--verify'],
            check=False)
        if subprocess_result.returncode:
            raise ValueError('Packaged shader integration differs from the pinned source variants.')
        for name, digest in PLAYER_SHADERS.items():
            if sha256(build / 'rtrenderer-patches/player-shaders' / name) != digest:
                raise ValueError(f'Unauthorized player shader variant: {name}')
        if len(manifests) != len(CONTRACTS) + 1:
            raise ValueError('Unexpected generated upstream integration variant manifests.')
        pipeline_dir = build / 'rtrenderer-patches/pipeline-cache'
        manifest = json.loads((pipeline_dir / 'manifest.json').read_text(encoding='utf-8'))
        if (manifest.get('format') != 'rtr-authorized-d3d12-bridge-v2' or manifest.get('target') != 'nvrhi_d3d12'
                or manifest.get('copiedTargetSources', 0) < 3 or manifest.get('officialSourcesUnmodified') is not True):
            raise ValueError('D3D12 bridge variant scope differs.')
        for name, original_digest in PIPELINE_ORIGINALS.items():
            original = sdk / 'External/Donut/nvrhi/src/d3d12' / name
            variant = pipeline_dir / name
            original_hash, variant_hash = sha256(original), sha256(variant)
            entry = manifest.get('files', {}).get(name, {})
            if (original_hash != original_digest or entry.get('officialSha256') != original_hash
                    or entry.get('variantSha256') != variant_hash or variant_hash != PIPELINE_VARIANTS[name]):
                raise ValueError(f'D3D12 bridge variant hash differs: {name}')
        same_path(manifest['files']['adapterHeader'], REPO_ROOT / 'renderer-rtxpt-adapter/src/main/cpp/rtxpt_d3d12_pipeline_cache.h')
        same_path(manifest['files']['uploadMaintenance'], REPO_ROOT / 'renderer-rtxpt-adapter/src/main/cpp/rtxpt_d3d12_upload_maintenance.inl')
    return dict(AuthorizedExceptions=5, AuthorizedVariants=len(results) + 3, SourceContractsVerified=True,
                GeneratedVariantsVerified=require_generated, Variants=results, PlayerShaderVariants=PLAYER_SHADERS,
                NetworkGuarantee='Disabled sessions bypass Streamline initialization and native entry imports; enabled sessions can retain mandatory Streamline updates.')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--sdk-root', default='build/upstream-rtxpt/source')
    parser.add_argument('--build-root', default='build/upstream-rtxpt/native')
    parser.add_argument('--require-generated', action='store_true')
    args = parser.parse_args(argv)
    try:
        print(json.dumps(assert_rtxpt_authorized_patches(**vars(args)), ensure_ascii=False, indent=2))
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f'Authorized patch audit failed: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
