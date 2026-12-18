#!/usr/bin/env python3
"""Build, test, and package Linux amd64 and arm64 AppImages inside BuildLab."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import time
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
SYFT_VERSION = '1.51.0'
LINUXDEPLOY_TAG = '1-alpha-20251107-1'
AUTOCONF_ARCHIVE = (
    'https://ftp.gnu.org/gnu/autoconf-archive/autoconf-archive-2024.10.16.tar.xz',
    '7bcd5d001916f3a50ed7436f4f700e3d2b1bade3ed803219c592d62502a57363',
)
TOOLS = {
    'amd64': {
        'syft': (
            f'https://github.com/anchore/syft/releases/download/v{SYFT_VERSION}/syft_{SYFT_VERSION}_linux_amd64.tar.gz',
            '2a2e837a2c8d59ec9af5472ee22d3b04ee463c4e44476ecf993fd1e5ab6ebc7f',
        ),
        'linuxdeploy': (
            f'https://github.com/linuxdeploy/linuxdeploy/releases/download/{LINUXDEPLOY_TAG}/linuxdeploy-x86_64.AppImage',
            'c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d',
        ),
        'plugin_qt': (
            'https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage',
            'cfc1055b2b9dbc08412b579f20990b7b41a17b61beaa5847dc9477c96c9e9617',
        ),
        'debs': [
            ('http://archive.ubuntu.com/ubuntu/pool/main/libs/libsecret/libsecret-1-0_0.21.4-1build3_amd64.deb',
             '7d7263ffc92c33042328f99c93433a846e8d9e549876dab18ba18606e6541ecd'),
            ('http://archive.ubuntu.com/ubuntu/pool/universe/libs/libsecret/libsecret-1-dev_0.21.4-1build3_amd64.deb',
             '54d8d5bca0a94450723e4ca529e0fdfa98dacb5c5808336adcc724e07148e358'),
        ],
        'gnu_triple': 'x86_64-linux-gnu',
    },
    'arm64': {
        'syft': (
            f'https://github.com/anchore/syft/releases/download/v{SYFT_VERSION}/syft_{SYFT_VERSION}_linux_arm64.tar.gz',
            '6c0466811541ea03add5213a60a1562f0851e4c0b0ecfdee1a694a9455285900',
        ),
        'linuxdeploy': (
            f'https://github.com/linuxdeploy/linuxdeploy/releases/download/{LINUXDEPLOY_TAG}/linuxdeploy-aarch64.AppImage',
            '620095110d693282b8ebeb244a95b5e911cf8f65f76c88b4b47d16ae6346fcff',
        ),
        'plugin_qt': (
            'https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-aarch64.AppImage',
            'd5b5a9020065cefda8c7af7c9500f686b23640eac50c88201a81752c6ee2e49c',
        ),
        'runtime': (
            'https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-aarch64',
            '9a72a744d221576c9347ec074243acc5c3c7568896b12714e0e82e9f0bf47900',
        ),
        'debs': [
            ('http://ports.ubuntu.com/ubuntu-ports/pool/main/libs/libsecret/libsecret-1-0_0.21.4-1build3_arm64.deb',
             'b489847c20b4990e9e97dc701215c2af40ac071d9f1d465196a8a215b17ae2a4'),
            ('http://ports.ubuntu.com/ubuntu-ports/pool/universe/libs/libsecret/libsecret-1-dev_0.21.4-1build3_arm64.deb',
             '8018a125ee7b98eef88749bc8e716bb3d4feee48de8cab7035a3c7c984d8480d'),
        ],
        'gnu_triple': 'aarch64-linux-gnu',
    },
}


def digest(path, algorithm='sha256'):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, algorithm).hexdigest()


def download(url, path, expected, algorithm='sha256'):
    if path.is_file() and digest(path, algorithm) == expected:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(path.suffix + '.partial')
    for attempt in range(3):
        try:
            print('Downloading ' + url, flush=True)
            request = urllib.request.Request(url, headers={'User-Agent': 'Aeris-local-build/1.0'})
            with urllib.request.urlopen(request, timeout=180) as response, temporary.open('wb') as stream:
                shutil.copyfileobj(response, stream)
            actual = digest(temporary, algorithm)
            if actual != expected:
                raise ValueError(f'Download checksum mismatch for {url}: got {actual}, expected {expected}')
            temporary.replace(path)
            return
        except (OSError, ValueError):
            temporary.unlink(missing_ok=True)
            if attempt == 2:
                raise
            time.sleep(2)


class LinuxBuilder:
    def __init__(self, mode, jobs):
        self.mode = mode
        self.jobs = jobs
        self.arch = 'amd64' if mode == 'amd64' else 'arm64'
        self.cache = Path(os.environ.get('BUILDLAB_CACHE', ROOT / 'build-deps/cache')) / 'aeris'
        self.out = Path(os.environ.get('BUILDLAB_ARTIFACTS', ROOT / 'artifacts'))
        self.out.mkdir(parents=True, exist_ok=True)
        self.env = dict(os.environ)
        self.env.update(VCPKG_DISABLE_METRICS='1', VCPKG_MAX_CONCURRENCY=str(jobs),
                        CMAKE_BUILD_PARALLEL_LEVEL=str(jobs))
        baseline = json.loads((ROOT / 'vcpkg.json').read_text())['builtin-baseline']
        self.record = {
            'application': 'com.cyberfracture.aeris',
            'mode': mode,
            'verified': False,
            'version': re.search(r'project\(Aeris VERSION ([0-9.]+)', (ROOT / 'CMakeLists.txt').read_text())[1],
            'revision': subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip(),
            'platform': platform.platform(),
            'architecture': platform.machine(),
            'vcpkgBaseline': baseline,
            'syftVersion': SYFT_VERSION,
            'started': datetime.datetime.now(datetime.timezone.utc).isoformat(),
            'checks': [],
        }

    def run(self, argv, check=None, cwd=ROOT, env=None):
        run_env = self.env if env is None else env
        argv = list(map(str, argv))
        print('+ ' + repr(argv), flush=True)
        started = time.monotonic()
        process = subprocess.run(argv, cwd=cwd, env=run_env)
        if check:
            self.record['checks'].append({'name': check, 'exit_code': process.returncode,
                                          'seconds': round(time.monotonic() - started, 2)})
        process.check_returncode()

    def prepare_sysroot(self, arch):
        spec = TOOLS[arch]
        sysroot = self.cache / f'sysroot-{arch}'
        marker = sysroot / '.complete-v2'
        if not marker.is_file():
            if sysroot.exists():
                shutil.rmtree(sysroot)
            sysroot.mkdir(parents=True)
            for url, sha in spec['debs']:
                name = url.rsplit('/', 1)[1]
                archive = self.cache / 'downloads' / name
                download(url, archive, sha)
                self.run(['dpkg-deb', '-x', archive, sysroot])
            pc = sysroot / 'usr/lib' / spec['gnu_triple'] / 'pkgconfig/libsecret-1.pc'
            text = pc.read_text(encoding='utf-8')
            text = re.sub(r'^prefix=/usr$', f'prefix={sysroot}/usr', text, flags=re.M)
            # Dynamic linking uses system libgcrypt20; omit private static-only dep.
            text = re.sub(r'^Requires\.private:.*$', '', text, flags=re.M)
            pc.write_text(text, encoding='utf-8')
            marker.touch()
        return sysroot

    def prepare_deploy_tools(self, arch):
        spec = TOOLS[arch]
        tools = self.cache / f'tools-{arch}'
        syft_dir = tools / f'syft-{SYFT_VERSION}'
        if not (syft_dir / 'syft').is_file():
            url, sha = spec['syft']
            archive = self.cache / 'downloads' / url.rsplit('/', 1)[1]
            download(url, archive, sha)
            syft_dir.mkdir(parents=True, exist_ok=True)
            with tarfile.open(archive) as tar:
                tar.extractall(syft_dir, filter='data')
        deploy_dir = tools / 'linuxdeploy'
        deploy_dir.mkdir(parents=True, exist_ok=True)
        linuxdeploy = deploy_dir / 'linuxdeploy'
        plugin_qt = deploy_dir / 'linuxdeploy-plugin-qt'
        download(spec['linuxdeploy'][0], linuxdeploy, spec['linuxdeploy'][1])
        download(spec['plugin_qt'][0], plugin_qt, spec['plugin_qt'][1])
        linuxdeploy.chmod(0o755)
        plugin_qt.chmod(0o755)
        if 'runtime' in spec:
            runtime = deploy_dir / f'runtime-{arch}'
            download(spec['runtime'][0], runtime, spec['runtime'][1])
        self.env['PATH'] = str(syft_dir) + os.pathsep + self.env.get('PATH', '')
        return linuxdeploy

    def prepare_vcpkg(self):
        ac_prefix = self.cache / 'tools-common/autoconf-archive-2024.10.16'
        ac_marker = ac_prefix / '.complete'
        if not ac_marker.is_file():
            archive = self.cache / 'downloads/autoconf-archive-2024.10.16.tar.xz'
            download(AUTOCONF_ARCHIVE[0], archive, AUTOCONF_ARCHIVE[1])
            work = self.cache / 'tools-common/src'
            work.mkdir(parents=True, exist_ok=True)
            src = work / 'autoconf-archive-2024.10.16'
            if src.exists():
                shutil.rmtree(src)
            with tarfile.open(archive) as tar:
                tar.extractall(work, filter='data')
            self.run(['bash', src / 'configure', f'--prefix={ac_prefix}'], cwd=src)
            self.run(['make', 'install'], 'autoconf-archive-install', cwd=src)
            ac_marker.touch()
        aclocal_dir = str(ac_prefix / 'share/aclocal')
        self.env['ACLOCAL_PATH'] = aclocal_dir + (':' + self.env['ACLOCAL_PATH'] if self.env.get('ACLOCAL_PATH') else '')
        baseline = self.record['vcpkgBaseline']
        vcpkg = self.cache / ('vcpkg-' + baseline)
        binary = vcpkg / 'vcpkg'
        if not (vcpkg / '.git').exists():
            self.run(['git', 'init', vcpkg])
            self.run(['git', '-C', vcpkg, 'remote', 'add', 'origin', 'https://github.com/microsoft/vcpkg.git'])
        if not binary.is_file():
            self.run(['git', '-C', vcpkg, 'fetch', '--depth', '1', 'origin', baseline])
            self.run(['git', '-C', vcpkg, 'checkout', '--detach', baseline])
            self.run(['bash', vcpkg / 'bootstrap-vcpkg.sh', '-disableMetrics'])
        actual = subprocess.check_output(['git', '-C', vcpkg, 'rev-parse', 'HEAD'], text=True).strip()
        if actual != baseline:
            raise RuntimeError('Cached vcpkg checkout does not match pinned baseline')
        for name in ['downloads/vcpkg', 'vcpkg-binary', 'vcpkg-buildtrees', 'vcpkg-packages']:
            (self.cache / name).mkdir(parents=True, exist_ok=True)
        self.env['VCPKG_ROOT'] = str(vcpkg)
        self.env['VCPKG_DOWNLOADS'] = str(self.cache / 'downloads/vcpkg')
        self.env['VCPKG_BINARY_SOURCES'] = f'clear;files,{self.cache / "vcpkg-binary"},readwrite'
        return binary, vcpkg / 'scripts/buildsystems/vcpkg.cmake'

    def vcpkg_install(self, binary, triplet, host_triplet, check_name):
        # Clear cross CC/CXX/AR during vcpkg invocation so vcpkg picks per-triplet compilers cleanly.
        clean = {k: v for k, v in self.env.items() if k not in ('CC', 'CXX', 'AR')}
        self.run([binary, 'install', '--triplet', triplet, f'--host-triplet={host_triplet}',
                  f'--x-manifest-root={ROOT}', f'--x-install-root={ROOT / "vcpkg_installed"}',
                  f'--overlay-triplets={ROOT / "packaging/triplets"}',
                  f'--x-buildtrees-root={self.cache / "vcpkg-buildtrees"}',
                  f'--x-packages-root={self.cache / "vcpkg-packages"}'], check_name, env=clean)

    def build_amd64(self):
        linuxdeploy = self.prepare_deploy_tools('amd64')
        sysroot = self.prepare_sysroot('amd64')
        binary, toolchain = self.prepare_vcpkg()
        self.vcpkg_install(binary, 'x64-linux-release', 'x64-linux-release', 'vcpkg-install-amd64')
        pc_dir = str(sysroot / 'usr/lib/x86_64-linux-gnu/pkgconfig')
        lib_dir = str(sysroot / 'usr/lib/x86_64-linux-gnu')
        build_env = dict(self.env)
        build_env['PKG_CONFIG_PATH'] = pc_dir + (':' + build_env['PKG_CONFIG_PATH'] if build_env.get('PKG_CONFIG_PATH') else '')
        self.run([sys.executable, 'scripts/build-keychain.py',
                  '--prefix', 'build-deps/install', '--build-dir', 'build-deps/qtkeychain',
                  '--source-dir', str(self.cache / 'qtkeychain-source'),
                  '--jobs', str(self.jobs)], 'qtkeychain-build-amd64', env=build_env)
        prefix = str(ROOT / 'build-deps/install')
        self.run(['cmake', '-S', '.', '-B', 'build-release', '-G', 'Ninja',
                  '-DCMAKE_BUILD_TYPE=Release',
                  f'-DCMAKE_TOOLCHAIN_FILE={toolchain}',
                  '-DVCPKG_TARGET_TRIPLET=x64-linux-release',
                  '-DVCPKG_HOST_TRIPLET=x64-linux-release', '-DVCPKG_MANIFEST_INSTALL=OFF',
                  f'-DVCPKG_OVERLAY_TRIPLETS={ROOT / "packaging/triplets"}',
                  f'-DVCPKG_INSTALLED_DIR={ROOT / "vcpkg_installed"}',
                  f'-DCMAKE_PREFIX_PATH={prefix}',
                  f'-DQt6Keychain_DIR={ROOT / "build-deps/install/lib/cmake/Qt6Keychain"}',
                  f'-DCMAKE_EXE_LINKER_FLAGS=-Wl,-rpath-link,{lib_dir}'],
                 'configure-amd64', env=build_env)
        self.run(['cmake', '--build', 'build-release', '--parallel', str(self.jobs)],
                 'build-amd64', env=build_env)
        ld_path = f'{ROOT / "build-deps/install/lib"}:{lib_dir}'
        if build_env.get('LD_LIBRARY_PATH'):
            ld_path += ':' + build_env['LD_LIBRARY_PATH']
        run_env = dict(build_env, LD_LIBRARY_PATH=ld_path)
        self.run(['ctest', '--test-dir', 'build-release', '--output-on-failure',
                  '--output-junit', self.out / 'ctest.linux_amd64.xml'], 'ctest-amd64', env=run_env)
        pkg_env = dict(run_env, LINUXDEPLOY=str(linuxdeploy),
                       VCPKG_DIR=str(ROOT / 'vcpkg_installed/x64-linux-release'))
        self.run(['bash', 'scripts/package-linux.sh', 'build-release', 'release-assets'],
                 'package-amd64', env=pkg_env)
        appimage = ROOT / 'release-assets/aeris_linux_amd64.AppImage'
        xcb_env = dict(self.env, APPIMAGE_EXTRACT_AND_RUN='1', QT_QPA_PLATFORM='xcb')
        self.run(['xvfb-run', '-a', str(appimage), '--smoke-test'], 'smoke-xcb-amd64', env=xcb_env)
        if shutil.which('weston'):
            self.run(['bash', 'scripts/smoke-linux.sh', str(appimage)], 'smoke-wayland-amd64')
        for name in ('aeris_linux_amd64.AppImage', 'aeris_linux_amd64.sbom.json'):
            shutil.copy2(ROOT / 'release-assets' / name, self.out / name)
        self.record['dependencies'] = json.loads((ROOT / 'build-release/dependencies.json').read_text())
        self.record['verified'] = True

    def build_arm64_cross(self):
        linuxdeploy = self.prepare_deploy_tools('arm64')
        sysroot = self.prepare_sysroot('arm64')
        binary, toolchain = self.prepare_vcpkg()
        self.vcpkg_install(binary, 'arm64-linux-release', 'x64-linux-release', 'vcpkg-install-arm64')
        pc_libdir = ':'.join([
            str(sysroot / 'usr/lib/aarch64-linux-gnu/pkgconfig'),
            '/usr/lib/aarch64-linux-gnu/pkgconfig',
            '/usr/share/pkgconfig',
        ])
        cross_env = dict(self.env, PKG_CONFIG_LIBDIR=pc_libdir, PKG_CONFIG_PATH='')
        self.run([sys.executable, 'scripts/build-keychain.py',
                  '--prefix', 'build-deps/install-arm64',
                  '--build-dir', 'build-deps/qtkeychain-arm64',
                  '--source-dir', str(self.cache / 'qtkeychain-source'),
                  '--jobs', str(self.jobs),
                  '--cmake-arg=-DCMAKE_TOOLCHAIN_FILE=/opt/buildlab/linux-arm64.cmake',
                  f'--cmake-arg=-DCMAKE_FIND_ROOT_PATH={sysroot / "usr"};/usr/aarch64-linux-gnu;/usr'],
                 'qtkeychain-cross-arm64', env=cross_env)
        # Configure Aeris with vcpkg arm64-linux-release chained with BuildLab's linux-arm64 toolchain.
        clean = {k: v for k, v in cross_env.items() if k not in ('CC', 'CXX', 'AR')}
        chain_tc = ROOT / 'build-deps/aeris-linux-arm64.cmake'
        chain_tc.parent.mkdir(parents=True, exist_ok=True)
        chain_tc.write_text(
            'include("/opt/buildlab/linux-arm64.cmake")\n'
            f'list(PREPEND CMAKE_FIND_ROOT_PATH "{ROOT / "vcpkg_installed/arm64-linux-release"}" '
            f'"{ROOT / "build-deps/install-arm64"}" "{sysroot / "usr"}")\n',
            encoding='utf-8',
        )
        self.run(['cmake', '-S', '.', '-B', 'build-release-arm64', '-G', 'Ninja',
                  '-DCMAKE_BUILD_TYPE=Release',
                  f'-DCMAKE_TOOLCHAIN_FILE={toolchain}',
                  f'-DVCPKG_CHAINLOAD_TOOLCHAIN_FILE={chain_tc}',
                  '-DVCPKG_TARGET_TRIPLET=arm64-linux-release',
                  '-DVCPKG_HOST_TRIPLET=x64-linux-release',
                  '-DVCPKG_MANIFEST_INSTALL=OFF',
                  f'-DVCPKG_OVERLAY_TRIPLETS={ROOT / "packaging/triplets"}',
                  f'-DVCPKG_INSTALLED_DIR={ROOT / "vcpkg_installed"}',
                  f'-DOPENSSL_ROOT_DIR={ROOT / "vcpkg_installed/arm64-linux-release"}',
                  '-DQt6_DIR=/usr/lib/aarch64-linux-gnu/cmake/Qt6',
                  '-DQT_HOST_PATH=/usr',
                  '-DQT_HOST_PATH_CMAKE_DIR=/usr/lib/x86_64-linux-gnu/cmake',
                  f'-DQt6Keychain_DIR={ROOT / "build-deps/install-arm64/lib/cmake/Qt6Keychain"}',
                  f'-DCMAKE_EXE_LINKER_FLAGS=-Wl,-rpath-link,{sysroot / "usr/lib/aarch64-linux-gnu"}:/usr/lib/aarch64-linux-gnu',
                  '-DAERIS_FIXTURE_DIR=/tmp/aeris-arm64-fixtures'],
                 'configure-arm64', env=clean)
        self.run(['cmake', '--build', 'build-release-arm64', '--parallel', str(self.jobs)],
                 'build-arm64', env=clean)
        # Verify ELF architecture on built binaries.
        binaries = ['aeris', 'keychain_probe', 'test_core', 'test_import', 'test_storage', 'test_ui', 'test_order']
        for name in binaries:
            header = subprocess.check_output(['aarch64-linux-gnu-readelf', '-h',
                                              str(ROOT / 'build-release-arm64' / name)], text=True)
            if 'AArch64' not in header:
                raise RuntimeError(f'Binary is not AArch64: {name}')
        # Stage installed tree, tests, runtime libs, and vcpkg metadata for linux-arm64-emulated.
        stage = ROOT / 'build-stage-arm64'
        if stage.exists():
            shutil.rmtree(stage)
        stage.mkdir(parents=True)
        self.run(['cmake', '--install', 'build-release-arm64', '--prefix', '/usr'],
                 'install-stage-arm64', env=dict(self.env, DESTDIR=str(stage / 'AppDir')))
        self.run([sys.executable, 'scripts/normalize-dependencies.py',
                  'build-release-arm64/dependencies.json', 'vcpkg_installed/arm64-linux-release'])
        shutil.copy2(ROOT / 'build-release-arm64/dependencies.json', stage / 'dependencies.json')
        shutil.copy2(ROOT / 'build-release-arm64/dependencies.json',
                     stage / 'AppDir/usr/share/aeris/dependencies.json')
        tests_dir = stage / 'tests-bin'
        tests_dir.mkdir()
        for name in binaries[1:]:
            shutil.copy2(ROOT / 'build-release-arm64' / name, tests_dir / name)
        libs_dir = stage / 'extra-libs'
        libs_dir.mkdir()
        for src_dir in (ROOT / 'build-deps/install-arm64/lib', sysroot / 'usr/lib/aarch64-linux-gnu'):
            for lib in src_dir.glob('lib*.so*'):
                dest = libs_dir / lib.name
                if lib.is_symlink():
                    os.symlink(os.readlink(lib), dest)
                elif lib.is_file():
                    shutil.copy2(lib, dest)
        vcpkg_meta = stage / 'vcpkg_installed'
        (vcpkg_meta / 'vcpkg').mkdir(parents=True)
        shutil.copy2(ROOT / 'vcpkg_installed/vcpkg/status', vcpkg_meta / 'vcpkg/status')
        for copyright_file in (ROOT / 'vcpkg_installed/arm64-linux-release').glob('share/*/copyright'):
            target = vcpkg_meta / 'arm64-linux-release/share' / copyright_file.parent.name / 'copyright'
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(copyright_file, target)
        # Bundle SHA256-verified arm64 deploy tools so linux-arm64-emulated runs fully offline.
        tools_dst = stage / 'tools'
        tools_dst.mkdir()
        shutil.copy2(linuxdeploy, tools_dst / 'linuxdeploy')
        shutil.copy2(linuxdeploy.parent / 'linuxdeploy-plugin-qt', tools_dst / 'linuxdeploy-plugin-qt')
        shutil.copy2(linuxdeploy.parent / 'runtime-arm64', tools_dst / 'runtime-aarch64')
        shutil.copy2(self.cache / 'tools-arm64' / f'syft-{SYFT_VERSION}' / 'syft', tools_dst / 'syft')
        for tool in tools_dst.iterdir():
            tool.chmod(0o755)
        tarball = self.out / 'linux-arm64-stage.tar.gz'
        with tarfile.open(tarball, 'w:gz', dereference=False) as tar:
            tar.add(stage, arcname='stage')
        self.record['dependencies'] = json.loads((stage / 'dependencies.json').read_text())
        self.record['verified'] = True

    def package_arm64_vm(self):
        if platform.machine().lower() != 'aarch64':
            raise RuntimeError('arm64-package must run on an aarch64 Linux guest')
        inputs = Path(os.environ['BUILDLAB_INPUTS'])
        stage_archives = list(inputs.glob('*/artifacts/linux-arm64-stage.tar.gz'))
        if len(stage_archives) != 1:
            raise RuntimeError(f'Expected 1 linux-arm64-stage.tar.gz in BUILDLAB_INPUTS, found {stage_archives}')
        work = ROOT / 'build-arm64-vm'
        if work.exists():
            shutil.rmtree(work)
        work.mkdir(parents=True)
        with tarfile.open(stage_archives[0]) as tar:
            tar.extractall(work, filter='tar')
        stage = work / 'stage'
        fixtures_link = Path('/tmp/aeris-arm64-fixtures')
        if fixtures_link.is_symlink() or fixtures_link.exists():
            fixtures_link.unlink()
        os.symlink(ROOT / 'tests/fixtures', fixtures_link)
        extra_libs = str(stage / 'extra-libs')
        test_env = dict(self.env, LD_LIBRARY_PATH=extra_libs, QT_QPA_PLATFORM='offscreen')
        for suite in ('core', 'import', 'storage', 'ui', 'order'):
            self.run([stage / 'tests-bin' / f'test_{suite}'], f'native-arm64-test-{suite}', env=test_env)
        keyring_env = dict(test_env, DBUS_SESSION_BUS_ADDRESS='unix:path=/nonexistent-aeris-test-bus')
        self.run([stage / 'tests-bin/keychain_probe', '--expect-unavailable'],
                 'native-arm64-keyring-unavailable', env=keyring_env)
        tools_dir = stage / 'tools'
        if (tools_dir / 'linuxdeploy').is_file() and (tools_dir / 'syft').is_file():
            linuxdeploy = tools_dir / 'linuxdeploy'
            self.env['PATH'] = str(tools_dir) + os.pathsep + self.env.get('PATH', '')
        else:
            linuxdeploy = self.prepare_deploy_tools('arm64')
        appdir = stage / 'AppDir'
        self.run([sys.executable, 'scripts/licenses.py',
                  appdir / 'usr/share/aeris/licenses',
                  '--vcpkg', stage / 'vcpkg_installed/arm64-linux-release'], 'licenses-arm64')
        out_dir = ROOT / 'release-assets'
        out_dir.mkdir(exist_ok=True)
        appimage = out_dir / 'aeris_linux_arm64.AppImage'
        deploy_env = dict(
            self.env,
            LD_LIBRARY_PATH=extra_libs,
            QMAKE='qmake6',
            EXTRA_QT_MODULES='waylandcompositor',
            EXTRA_QT_PLUGINS='platforms;imageformats;wayland-decoration-client;wayland-graphics-integration-client;wayland-shell-integration',
            EXTRA_PLATFORM_PLUGINS='libqwayland-generic.so;libqwayland-egl.so;libqxcb.so',
            OUTPUT=str(appimage),
            APPIMAGE_EXTRACT_AND_RUN='1',
        )
        if (tools_dir / 'runtime-aarch64').is_file():
            deploy_env['LDAI_RUNTIME_FILE'] = str(tools_dir / 'runtime-aarch64')
        self.run([linuxdeploy, '--appdir', appdir, '--plugin', 'qt', '--output', 'appimage'],
                 'linuxdeploy-arm64', env=deploy_env)
        if not any(appdir.rglob('*qxcb*')):
            raise RuntimeError('Missing qxcb plugin in arm64 AppDir')
        if not any(appdir.rglob('*qwayland*')):
            raise RuntimeError('Missing qwayland plugin in arm64 AppDir')
        for group in ('wayland-decoration-client', 'wayland-graphics-integration-client', 'wayland-shell-integration'):
            if not any((appdir / 'usr/plugins' / group).glob('*.so')):
                raise RuntimeError(f'Missing {group} plugins in arm64 AppDir')
        sbom = out_dir / 'aeris_linux_arm64.sbom.json'
        self.run(['syft', f'dir:{appdir}', '-o', f'spdx-json={sbom}'], 'syft-arm64')
        self.run([sys.executable, 'scripts/complete-sbom.py', sbom,
                  '--vcpkg', stage / 'vcpkg_installed/arm64-linux-release',
                  '--build', stage], 'complete-sbom-arm64')
        self.run([sys.executable, 'scripts/check-sbom.py', sbom], 'check-sbom-arm64')
        # Smoke test AppImage natively on ARM64 VM on real Xorg DISPLAY=:0.
        self.run([appimage, '--smoke-test'], 'smoke-xcb-arm64',
                 env=dict(self.env, APPIMAGE_EXTRACT_AND_RUN='1', DISPLAY=':0', QT_QPA_PLATFORM='xcb'))
        for name in ('aeris_linux_arm64.AppImage', 'aeris_linux_arm64.sbom.json'):
            shutil.copy2(out_dir / name, self.out / name)
        self.record['dependencies'] = json.loads((stage / 'dependencies.json').read_text())
        self.record['verified'] = True

    def _prepare_keychain_source(self):
        keychain_src = self.cache / 'qtkeychain-source'
        keychain_py = (ROOT / 'scripts/build-keychain.py').read_text()
        kc_commit = re.search(r"commit\s*=\s*'([0-9a-f]+)'", keychain_py, flags=re.IGNORECASE)[1]
        if not (keychain_src / '.git').exists():
            self.run(['git', 'init', keychain_src])
            self.run(['git', '-C', keychain_src, 'remote', 'add', 'origin', 'https://github.com/frankosterfeld/qtkeychain.git'])
        if subprocess.run(['git', '-C', keychain_src, 'cat-file', '-e', f'{kc_commit}^{{commit}}']).returncode != 0:
            self.run(['git', '-C', keychain_src, 'fetch', '--depth', '1', 'origin', kc_commit])
        self.run(['git', '-C', keychain_src, 'checkout', '--detach', kc_commit])
        return keychain_src

    def build_macos_seed(self):
        self.prepare_vcpkg()
        baseline = self.record['vcpkgBaseline']
        vcpkg_dir = self.cache / ('vcpkg-' + baseline)
        # Parse vcpkg-tool-metadata.txt for the pinned macOS vcpkg binary.
        meta = dict(line.split('=', 1) for line in (vcpkg_dir / 'scripts/vcpkg-tool-metadata.txt').read_text().splitlines() if '=' in line)
        tag = meta['VCPKG_TOOL_RELEASE_TAG'].strip()
        mac_vcpkg = self.cache / 'downloads' / f'vcpkg-macos-{tag}'
        download(f'https://github.com/microsoft/vcpkg-tool/releases/download/{tag}/vcpkg-macos',
                 mac_vcpkg, meta['VCPKG_MACOS_SHA'].strip(), algorithm='sha512')
        mac_vcpkg.chmod(0o755)
        # Fetch macOS vcpkg tool archives from vcpkg-tools.json.
        vcpkg_tools = json.loads((vcpkg_dir / 'scripts/vcpkg-tools.json').read_text())['tools']
        mac_vcpkg_tools = []
        for tool_name in ('cmake', 'ninja'):
            entry = next(t for t in vcpkg_tools if t.get('name') == tool_name and t.get('os') == 'osx')
            archive_name = entry['archive']
            dest = self.cache / 'downloads' / archive_name
            download(entry['url'], dest, entry['sha512'], algorithm='sha512')
            mac_vcpkg_tools.append((dest, archive_name))
        # Fetch macOS syft + GNU autotools archives.
        mac_syft_name = f'syft_{SYFT_VERSION}_darwin_amd64.tar.gz'
        mac_syft = self.cache / 'downloads' / mac_syft_name
        download(f'https://github.com/anchore/syft/releases/download/v{SYFT_VERSION}/{mac_syft_name}',
                 mac_syft, 'cddf9a044145caf0a1a3194d00d1dd51a1666f4814f2919cdb4768a0c062ad95')
        autotools_specs = [
            ('m4', '1.4.20', 'e236ea3a1ccf5f6c270b1c4bb60726f371fa49459a8eaaebc90b216b328daf2b'),
            ('autoconf', '2.72', 'ba885c1319578d6c94d46e9b0dceb4014caafe2490e437a0dbca3f270a223f5a'),
            ('automake', '1.17', '8920c1fc411e13b90bf704ef9db6f29d540e76d232cb3b2c9f4dc4cc599bd990'),
            ('libtool', '2.5.4', 'f81f5860666b0bc7d84baddefa60d1cb9fa6fceb2398cc3baca6afaa60266675'),
            ('autoconf-archive', '2024.10.16', '7bcd5d001916f3a50ed7436f4f700e3d2b1bade3ed803219c592d62502a57363'),
        ]
        autotool_files = []
        for name, ver, sha in autotools_specs:
            fname = f'{name}-{ver}.tar.xz'
            dest = self.cache / 'downloads' / fname
            download(f'https://ftp.gnu.org/gnu/{name}/{fname}', dest, sha)
            autotool_files.append((dest, fname))
        keychain_src = self._prepare_keychain_source()
        seed = self.out / 'macos-offline-seed.tar'
        def _vcpkg_filter(ti):
            if ti.name == f'vcpkg-{baseline}/vcpkg':
                return None
            return ti
        with tarfile.open(seed, 'w', dereference=False) as tar:
            tar.add(vcpkg_dir, arcname=f'vcpkg-{baseline}', filter=_vcpkg_filter)
            tar.add(mac_vcpkg, arcname=f'vcpkg-{baseline}/vcpkg')
            tar.add(keychain_src, arcname='qtkeychain-source')
            vcpkg_dl = self.cache / 'downloads/vcpkg'
            for item in sorted(vcpkg_dl.iterdir()):
                if not item.is_file() or item.name.endswith('.part'):
                    continue
                if any(tok in item.name for tok in ('-linux-', 'patchelf-')):
                    continue
                tar.add(item, arcname=f'downloads/vcpkg/{item.name}')
            for src, archive_name in mac_vcpkg_tools:
                tar.add(src, arcname=f'downloads/vcpkg/{archive_name}')
            tar.add(mac_syft, arcname=f'downloads/{mac_syft_name}')
            for src, fname in autotool_files:
                tar.add(src, arcname=f'downloads/{fname}')
        self.record['verified'] = True

    def build_windows_seed(self):
        binary, _ = self.prepare_vcpkg()
        baseline = self.record['vcpkgBaseline']
        vcpkg_dir = self.cache / ('vcpkg-' + baseline)
        meta = dict(line.split('=', 1) for line in (vcpkg_dir / 'scripts/vcpkg-tool-metadata.txt').read_text().splitlines() if '=' in line)
        tag = meta['VCPKG_TOOL_RELEASE_TAG'].strip()
        win_vcpkg = self.cache / 'downloads' / f'vcpkg-win-{tag}.exe'
        download(f'https://github.com/microsoft/vcpkg-tool/releases/download/{tag}/vcpkg.exe',
                 win_vcpkg, '7c4019759e715731e068fe689b91e3c95c0dd2d3e64da80300c0e90cc3ca565b', algorithm='sha256')
        vcpkg_tools = json.loads((vcpkg_dir / 'scripts/vcpkg-tools.json').read_text())['tools']
        win_vcpkg_files = []
        for tool_name, arch_match in (
            ('cmake', ('amd64',)),
            ('ninja', ('x64',)),
            ('7zip', ('amd64',)),
            ('7zr', (None,)),
            ('powershell-core', ('x64',)),
            ('python3', ('amd64',)),
        ):
            entry = next(t for t in vcpkg_tools
                         if t.get('name') == tool_name and t.get('os') == 'windows'
                         and t.get('arch') in arch_match)
            archive_name = entry.get('archive') or f"{entry['sha512'][:8]}-{entry['executable']}"
            dest = self.cache / 'downloads' / archive_name
            download(entry['url'], dest, entry['sha512'], algorithm='sha512')
            win_vcpkg_files.append((dest, archive_name))
        extra_win_vcpkg = [
            ('https://raw.githubusercontent.com/mesonbuild/meson/70598bb7825f0f804fb31ec2795de5e79e7692a0/COPYING',
             'meson-1.12.1-COPYING',
             '98f6b79b778f7b0a15415bd750c3a8a097d650511cb4ec8115188e115c47053fe700f578895c097051c9bc3dfb6197c2b13a15de203273e1a3218884f86e90e8'),
            ('https://github.com/mesonbuild/meson/archive/1.12.1.tar.gz',
             'meson-1.12.1.tar.gz',
             '0cc8434dbdfb2e32dd98277ca37c221c1e720dfc2922d49c749e0c70ec0a5e23bf4e15378814e2f17b1dc65ec6ec93d23df5ec31b2f7ed995a4ae36f4522c24a'),
            ('https://github.com/pkgconf/pkgconf/archive/pkgconf-3.0.3.tar.gz',
             'pkgconf-pkgconf-pkgconf-3.0.3.tar.gz',
             '4e49bb7b10c6fdebfa1175b4c33138b8aeca2582e49adb5c7ba66d08e8614771ef060b0c2673bd098c1aed821c8ade1a6dd276c1f4ac6e29bd7efcb8f4c0402e'),
            ('https://mirror.msys2.org/mingw/mingw64/mingw-w64-x86_64-pkgconf-1~3.0.7-1-any.pkg.tar.zst',
             'msys2-mingw-w64-x86_64-pkgconf-1~3.0.7-1-any.pkg.tar.zst',
             '27a88825f334d8fe2477f193eaa30785f3b79aa03e07f5793611fe29c9b7dc552338216a4a1f24d2801a467dd453295c077fa07a9c6b83b882afd6bb3928ddec'),
            ('https://mirror.msys2.org/msys/x86_64/msys2-runtime-3.6.10-4-x86_64.pkg.tar.zst',
             'msys2-msys2-runtime-3.6.10-4-x86_64.pkg.tar.zst',
             'b0380c668456dbbcbee5695181be446357b9e1765a51cdf7140f247ccb06c37e064c79b17a0d50f3faa21eb13d08f228608ceb729a87c0862742e8b6161bc281'),
            ('https://github.com/StrawberryPerl/Perl-Dist-Strawberry/releases/download/SP_54221_64bit/strawberry-perl-5.42.2.1-64bit-portable.zip',
             'strawberry-perl-5.42.2.1-64bit-portable.zip',
             'e37c541bb6c4f1c0187bf8ba22b19ce9ead87f6bd1e68c05e7fc4eb2c10a4183c3ee732bf1b26071939f525861fae62b6bef04100b31504ab50fffe7526f84e3'),
            ('https://www.nasm.us/pub/nasm/releasebuilds/3.01/win64/nasm-3.01-win64.zip',
             'nasm-3.01-win64.zip',
             '771c238ddb17c98d5736ccaba4ade1d1601d896f09e588489cb43a4f6381bc0ae14d1869f5316fe94f847f54867e65cf12665529b1e7ad88e5e7d3e162719a4f'),
            ('https://download.qt.io/official_releases/jom/jom_1_1_7.zip',
             'jom_1_1_7.zip',
             'f48ffee06d10012100adf7bf89059a5fee17d97a7f7cb25d0e216be939c366f26014688107d9ed4ce43845a2bea2601d22813df462358c87449723e297f14677'),
        ]
        for url, fname, sha512 in extra_win_vcpkg:
            dest = self.cache / 'downloads' / fname
            download(url, dest, sha512, algorithm='sha512')
            win_vcpkg_files.append((dest, fname))
        win_syft_name = f'syft_{SYFT_VERSION}_windows_amd64.zip'
        win_syft = self.cache / 'downloads' / win_syft_name
        download(f'https://github.com/anchore/syft/releases/download/v{SYFT_VERSION}/{win_syft_name}',
                 win_syft, 'fc5ffaeffb993576ece9c791da5a688fb2c8969a1479bbfe58583672c64da336')
        nsis_name = 'nsis-3.13.zip'
        nsis = self.cache / 'downloads' / nsis_name
        download('https://downloads.sourceforge.net/project/nsis/NSIS%203/3.13/nsis-3.13.zip',
                 nsis, 'ba63dffc4410ee89193e1cb5a41989991bd77c61068da17e3156d136b7b0b3d8')
        keychain_src = self._prepare_keychain_source()
        seed = self.out / 'windows-offline-seed.tar'
        def _vcpkg_filter(ti):
            if ti.name == f'vcpkg-{baseline}/vcpkg':
                return None
            return ti
        with tarfile.open(seed, 'w', dereference=False) as tar:
            tar.add(vcpkg_dir, arcname=f'vcpkg-{baseline}', filter=_vcpkg_filter)
            tar.add(win_vcpkg, arcname=f'vcpkg-{baseline}/vcpkg.exe')
            tar.add(keychain_src, arcname='qtkeychain-source')
            vcpkg_dl = self.cache / 'downloads/vcpkg'
            for item in sorted(vcpkg_dl.iterdir()):
                if not item.is_file() or item.name.endswith('.part'):
                    continue
                if any(tok in item.name for tok in ('-linux-', 'patchelf-')):
                    continue
                tar.add(item, arcname=f'downloads/vcpkg/{item.name}')
            for src, archive_name in win_vcpkg_files:
                tar.add(src, arcname=f'downloads/vcpkg/{archive_name}')
            tar.add(win_syft, arcname=f'downloads/{win_syft_name}')
            tar.add(nsis, arcname=f'downloads/{nsis_name}')
        self.record['verified'] = True

    def execute(self):
        try:
            if self.mode == 'amd64':
                self.build_amd64()
            elif self.mode == 'arm64-cross':
                self.build_arm64_cross()
            elif self.mode == 'arm64-package':
                self.package_arm64_vm()
            elif self.mode == 'macos-seed':
                self.build_macos_seed()
            elif self.mode == 'windows-seed':
                self.build_windows_seed()
            elif self.mode == 'offline-seeds':
                self.build_macos_seed()
                self.build_windows_seed()
        except Exception as error:
            self.record['error'] = str(error)
            raise
        finally:
            self.record['finished'] = datetime.datetime.now(datetime.timezone.utc).isoformat()
            self.record['artifacts'] = {p.name: digest(p) for p in self.out.iterdir() if p.is_file()}
            (self.out / f'build-provenance.local.linux_{self.mode}.json').write_text(
                json.dumps(self.record, indent=2) + '\n', encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mode', required=True,
                        choices=('amd64', 'arm64-cross', 'arm64-package', 'macos-seed', 'windows-seed', 'offline-seeds'))
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    os.chdir(ROOT)
    LinuxBuilder(args.mode, args.jobs).execute()


if __name__ == '__main__':
    main()
