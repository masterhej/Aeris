#!/usr/bin/env python3
"""Prepare dependencies, build, test and package Aeris inside a native guest."""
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
import zipfile

ROOT = Path(__file__).resolve().parents[1]
QT_VERSION = '6.10.2'
AQT_VERSION = '3.3.0'
SYFT_VERSION = '1.51.0'
NSIS_VERSION = '3.13'
SYFT_HASHES = {
    'windows_amd64': 'fc5ffaeffb993576ece9c791da5a688fb2c8969a1479bbfe58583672c64da336',
    'darwin_amd64': 'cddf9a044145caf0a1a3194d00d1dd51a1666f4814f2919cdb4768a0c062ad95',
    'darwin_arm64': '4f37f4c7fefce0a68e4cf71ba3f5f9829a99e65d89b29f7ee41b8c2c10ea8c59',
}
NSIS_HASH = 'ba63dffc4410ee89193e1cb5a41989991bd77c61068da17e3156d136b7b0b3d8'
AUTOTOOLS = [
    ('m4', '1.4.20', 'e236ea3a1ccf5f6c270b1c4bb60726f371fa49459a8eaaebc90b216b328daf2b'),
    ('autoconf', '2.72', 'ba885c1319578d6c94d46e9b0dceb4014caafe2490e437a0dbca3f270a223f5a'),
    ('automake', '1.17', '8920c1fc411e13b90bf704ef9db6f29d540e76d232cb3b2c9f4dc4cc599bd990'),
    ('libtool', '2.5.4', 'f81f5860666b0bc7d84baddefa60d1cb9fa6fceb2398cc3baca6afaa60266675'),
    ('autoconf-archive', '2024.10.16', '7bcd5d001916f3a50ed7436f4f700e3d2b1bade3ed803219c592d62502a57363'),
]


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def download(url, path, expected):
    if path.is_file() and digest(path) == expected:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(path.suffix + '.partial')
    for attempt in range(3):
        try:
            print('Downloading ' + url, flush=True)
            request = urllib.request.Request(url, headers={'User-Agent': 'Aeris-local-build/0.1'})
            with urllib.request.urlopen(request, timeout=120) as response, temporary.open('wb') as stream:
                shutil.copyfileobj(response, stream)
            if digest(temporary) != expected:
                raise ValueError('Download checksum mismatch: ' + url)
            temporary.replace(path)
            return
        except (OSError, ValueError):
            temporary.unlink(missing_ok=True)
            if attempt == 2:
                raise
            time.sleep(2)


class Build:
    def __init__(self, target, jobs, all_arches=False, universal=False,
                 arm64_only=False, export_offline_seed=False):
        self.target, self.jobs = target, jobs
        self.windows = target == 'windows-x64'
        self.mac_arm64 = target == 'macos-arm64'
        self.all_arches = all_arches and self.windows
        self.arm64_only = arm64_only and self.windows
        self.universal = universal and (not self.windows)
        self.export_offline_seed = export_offline_seed
        if self.windows:
            if self.arm64_only:
                self.name = 'windows_arm64'
            elif self.all_arches:
                self.name = 'windows_all'
            else:
                self.name = 'windows_amd64'
            self.triplet = 'x64-windows'
            self.mac_host_arch = None
            self.mac_cross_arch = None
            self.mac_cross_triplet = None
        else:
            self.mac_host_arch = 'arm64' if self.mac_arm64 else 'x86_64'
            self.mac_cross_arch = 'x86_64' if self.mac_arm64 else 'arm64'
            self.triplet = 'arm64-osx-dynamic' if self.mac_arm64 else 'x64-osx-dynamic'
            self.mac_cross_triplet = 'x64-osx-dynamic' if self.mac_arm64 else 'arm64-osx-dynamic'
            if self.universal:
                self.name = 'macos_universal'
            else:
                self.name = 'macos_arm64' if self.mac_arm64 else 'macos_x64'
        self.cache = Path(os.environ.get('BUILDLAB_CACHE', ROOT / 'build-deps/cache')) / 'aeris'
        self.out = Path(os.environ.get('BUILDLAB_ARTIFACTS', ROOT / 'artifacts'))
        self.out.mkdir(parents=True, exist_ok=True)
        self.env = dict(os.environ)
        self.env.update(VCPKG_DISABLE_METRICS='1', VCPKG_MAX_CONCURRENCY=str(jobs),
                        CMAKE_BUILD_PARALLEL_LEVEL=str(jobs))
        if not self.windows:
            self.env.update(CC='/usr/bin/clang', CXX='/usr/bin/clang++')
            for extra_bin in ('/opt/homebrew/bin', '/opt/local/bin'):
                if Path(extra_bin).is_dir() and extra_bin not in self.env.get('PATH', '').split(os.pathsep):
                    self.env['PATH'] = extra_bin + os.pathsep + self.env.get('PATH', '')
        baseline = json.loads((ROOT / 'vcpkg.json').read_text())['builtin-baseline']
        limitations = ['Unsigned local build; no GitHub attestation']
        if self.arm64_only:
            limitations.append('Windows ARM64 cross-compiled and PE-audited only')
        elif self.all_arches:
            limitations.append('Windows x64 runtime-verified; Windows ARM64 cross-compiled and PE-audited only')
        elif self.universal and self.mac_arm64:
            limitations.append('macOS ARM64 slice runtime-verified natively; x86_64 slice audited (and Rosetta-tested if available)')
        elif self.universal:
            limitations.append('macOS x86_64 slice runtime-verified; macOS ARM64 slice cross-compiled and Mach-O-audited only')
        else:
            limitations.append(f'{self.target} single-arch runtime acceptance only')
        self.record = {
            'application': 'com.cyberfracture.aeris', 'target': target, 'verified': False,
            'version': re.search(r'project\(Aeris VERSION ([0-9.]+)',
                                 (ROOT / 'CMakeLists.txt').read_text())[1],
            'revision': subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip(),
            'platform': platform.platform(), 'architecture': platform.machine(), 'compilerJobs': jobs,
            'started': datetime.datetime.now(datetime.timezone.utc).isoformat(),
            'vcpkgBaseline': baseline, 'vcpkgTriplet': self.triplet,
            'vcpkgHostTriplet': self.triplet, 'qtVersion': QT_VERSION, 'aqtVersion': AQT_VERSION,
            'syftVersion': SYFT_VERSION, 'checks': [],
            'limitations': limitations,
        }

    def run(self, argv, check=None, cwd=ROOT, env=None):
        run_env = self.env if env is None else env
        argv = list(map(str, argv))
        resolved = shutil.which(argv[0], path=run_env.get('PATH'))
        if resolved:
            argv[0] = resolved
        print('+ ' + repr(argv), flush=True)
        started = time.monotonic()
        process = subprocess.run(argv, cwd=cwd, env=run_env)
        if check:
            self.record['checks'].append({'name': check, 'exit_code': process.returncode,
                                          'seconds': round(time.monotonic() - started, 2)})
        process.check_returncode()

    def msvc_env(self, arch):
        where = Path(os.environ.get('ProgramFiles(x86)', 'C:/Program Files (x86)')) / \
            'Microsoft Visual Studio/Installer/vswhere.exe'
        installation = subprocess.check_output(
            [str(where), '-latest', '-products', '*',
             '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
             '-property', 'installationPath'], text=True).strip()
        script = Path(installation) / 'Common7/Tools/VsDevCmd.bat'
        proc = subprocess.run(
            f'cmd.exe /d /s /c ""{script}" -arch={arch} -host_arch=amd64 >nul && set"',
            capture_output=True, text=True, check=True)
        merged = {k.upper(): v for k, v in self.env.items()}
        for line in proc.stdout.splitlines():
            if '=' in line and not line.startswith('='):
                key, value = line.split('=', 1)
                merged[key.upper()] = value
        # Ensure cached tools (syft) remain first on PATH.
        merged['PATH'] = str(self.syft_dir) + os.pathsep + merged.get('PATH', '')
        return merged

    def _import_offline_seed(self):
        inputs_root = os.environ.get('BUILDLAB_INPUTS')
        if not inputs_root:
            return
        label = 'windows' if self.windows else 'macos'
        seeds = sorted(Path(inputs_root).glob(f'*/artifacts/{label}-offline-seed.tar*'))
        if not seeds:
            return
        self.cache.mkdir(parents=True, exist_ok=True)
        baseline = self.record['vcpkgBaseline']
        refresh_dirs = {'qtkeychain-source', f'vcpkg-{baseline}'}
        for seed in seeds:
            print(f'Importing offline seed {seed} -> {self.cache}', flush=True)
            with tarfile.open(seed, 'r:*') as tar:
                members = tar.getmembers()
                top_dirs = {m.name.split('/', 1)[0] for m in members if m.name}
                for rel in refresh_dirs & top_dirs:
                    existing = self.cache / rel
                    if existing.exists():
                        shutil.rmtree(existing)
                for member in members:
                    target = self.cache / member.name
                    if member.isdir():
                        target.mkdir(parents=True, exist_ok=True)
                        continue
                    if target.exists() or target.is_symlink():
                        continue
                    target.parent.mkdir(parents=True, exist_ok=True)
                    tar.extract(member, self.cache, filter='tar')

    def _export_offline_seed(self):
        if not self.export_offline_seed:
            return
        baseline = self.record['vcpkgBaseline']
        label = 'windows' if self.windows else 'macos'
        seed = self.out / f'{label}-offline-seed.tar'
        print(f'Exporting offline seed -> {seed}', flush=True)
        with tarfile.open(seed, 'w', dereference=False) as tar:
            for rel in (f'vcpkg-{baseline}', 'vcpkg-binary', 'qtkeychain-source'):
                src = self.cache / rel
                if src.exists():
                    tar.add(src, arcname=rel)
            vcpkg_dl = self.cache / 'downloads/vcpkg'
            if vcpkg_dl.is_dir():
                for item in sorted(vcpkg_dl.iterdir()):
                    if item.is_file() and not item.name.endswith('.part'):
                        tar.add(item, arcname=f'downloads/vcpkg/{item.name}')
            dl_root = self.cache / 'downloads'
            if dl_root.is_dir():
                for item in sorted(dl_root.iterdir()):
                    if item.is_file() and (item.name.startswith('syft_') or item.name.startswith('nsis-')):
                        tar.add(item, arcname=f'downloads/{item.name}')

    def tools(self):
        self._import_offline_seed()
        tools = self.cache / 'tools'
        suffix = '.exe' if self.windows else ''
        syft = tools / f'syft-{SYFT_VERSION}'
        if not (syft / ('syft' + suffix)).is_file():
            host = 'windows' if self.windows else 'darwin'
            arch_tag = 'arm64' if self.mac_arm64 else 'amd64'
            extension = 'zip' if self.windows else 'tar.gz'
            name = f'syft_{SYFT_VERSION}_{host}_{arch_tag}.{extension}'
            archive = self.cache / 'downloads' / name
            download(f'https://github.com/anchore/syft/releases/download/v{SYFT_VERSION}/{name}',
                     archive, SYFT_HASHES[f'{host}_{arch_tag}'])
            syft.mkdir(parents=True, exist_ok=True)
            if self.windows:
                with zipfile.ZipFile(archive) as package:
                    package.extractall(syft)
            else:
                with tarfile.open(archive) as package:
                    package.extractall(syft, filter='data')
        self.syft_dir = syft
        self.env['PATH'] = str(syft) + os.pathsep + self.env.get('PATH', '')
        if self.windows:
            if not any(k.upper() == 'VCTOOLSREDISTDIR' for k in self.env):
                self.env = self.msvc_env('amd64')
            nsis = tools / f'nsis-{NSIS_VERSION}'
            if not (nsis / 'makensis.exe').is_file():
                archive = self.cache / 'downloads' / f'nsis-{NSIS_VERSION}.zip'
                download(f'https://downloads.sourceforge.net/project/nsis/NSIS%203/{NSIS_VERSION}/'
                         f'nsis-{NSIS_VERSION}.zip', archive, NSIS_HASH)
                with zipfile.ZipFile(archive) as package:
                    package.extractall(tools)
            self.env['AERIS_MAKENSIS'] = str(nsis / 'makensis.exe')
            self.record['nsisVersion'] = NSIS_VERSION
            # Expose preinstalled LLVM/clang (e.g. C:\Program Files\LLVM) to vcpkg's
            # scrubbed portfile environment for arm64-windows OpenSSL assembly.
            clang_exe = shutil.which('clang', path=self.env.get('PATH'))
            if not clang_exe:
                candidate = Path(os.environ.get('ProgramFiles', 'C:/Program Files')) / 'LLVM/bin/clang.exe'
                if candidate.is_file():
                    clang_exe = str(candidate)
            if clang_exe:
                llvm_root = Path(clang_exe).resolve().parents[1]
                vcpkg_clang_dir = self.cache / 'downloads/vcpkg/tools/clang/clang-21.1.8'
                if not (vcpkg_clang_dir / 'bin/clang.exe').is_file():
                    vcpkg_clang_dir.parent.mkdir(parents=True, exist_ok=True)
                    if vcpkg_clang_dir.exists():
                        shutil.rmtree(vcpkg_clang_dir)
                    subprocess.run(['cmd.exe', '/d', '/c', 'mklink', '/J',
                                    str(vcpkg_clang_dir), str(llvm_root)], check=True)

    def qt(self):
        self.qt_arm64_root = None
        if self.windows:
            prebuilt_x64 = Path('C:/BuildLab/qt/msvc2022_64')
            prebuilt_arm64 = Path('C:/BuildLab/qt/msvc2022_arm64')
            if (prebuilt_x64 / 'lib/cmake/Qt6/Qt6Config.cmake').is_file():
                qt = prebuilt_x64
                if self.all_arches or self.arm64_only:
                    if not (prebuilt_arm64 / 'lib/cmake/Qt6/Qt6Config.cmake').is_file():
                        raise RuntimeError('Missing prebuilt ARM64 Qt kit: ' + str(prebuilt_arm64))
                    self.qt_arm64_root = prebuilt_arm64
            else:
                if self.all_arches or self.arm64_only:
                    raise RuntimeError('ARM64 Windows builds require prebuilt C:/BuildLab/qt/msvc2022_arm64')
                qt = self._install_aqt_qt()
        else:
            prebuilt_mac = Path.home() / 'BuildLab/qt/macos'
            use_prebuilt = (prebuilt_mac / 'lib/cmake/Qt6/Qt6Config.cmake').is_file()
            if use_prebuilt and self.universal:
                qt_core = prebuilt_mac / 'lib/QtCore.framework/QtCore'
                if qt_core.is_file():
                    archs = subprocess.check_output(['lipo', '-archs', str(qt_core)], text=True).split()
                    if not ({'x86_64', 'arm64'} <= set(archs)):
                        use_prebuilt = False
            if use_prebuilt:
                qt = prebuilt_mac
            else:
                qt = self._install_aqt_qt()
        self.env['QT_ROOT_DIR'] = str(qt)
        self.env['CMAKE_PREFIX_PATH'] = str(qt)
        self.env['PATH'] = str(qt / 'bin') + os.pathsep + self.env['PATH']
        self.qt_root = qt

    def _install_aqt_qt(self):
        tools = self.cache / 'tools'
        venv = tools / f'aqt-{AQT_VERSION}-py{sys.version_info.major}{sys.version_info.minor}'
        python = venv / ('Scripts/python.exe' if self.windows else 'bin/python')
        if not python.is_file():
            self.run([sys.executable, '-m', 'venv', venv])
        if not (venv / '.complete').is_file():
            self.run([python, '-m', 'pip', 'install', f'aqtinstall=={AQT_VERSION}'])
            (venv / '.complete').touch()
        sdk = self.cache / f'qt-{QT_VERSION}-{self.target}'
        qt = sdk / QT_VERSION / ('msvc2022_64' if self.windows else 'macos')
        marker = sdk / '.complete'
        if not marker.is_file():
            archives = ['qtbase', 'qttools', 'qtsvg']
            if self.windows:
                archives += ['d3dcompiler_47', 'opengl32sw']
            for attempt in range(3):
                try:
                    self.run([python, '-m', 'aqt', 'install-qt',
                              'windows' if self.windows else 'mac', 'desktop', QT_VERSION,
                              'win64_msvc2022_64' if self.windows else 'clang_64', '--outputdir', sdk,
                              '--keep', '--archive-dest', self.cache / 'downloads/qt',
                              '--archives', *archives])
                    break
                except subprocess.CalledProcessError:
                    if attempt == 2:
                        raise
                    time.sleep(5)
            if not (qt / 'lib/cmake/Qt6/Qt6Config.cmake').is_file():
                raise RuntimeError('Qt installation incomplete: ' + str(qt))
            marker.touch()
        return qt

    def autotools(self):
        if self.windows:
            return
        # If Homebrew already provides autoconf/automake/glibtoolize/autoconf-archive, reuse them.
        hb_aclocal = Path('/opt/homebrew/share/aclocal')
        if (shutil.which('autoconf', path=self.env.get('PATH'))
                and shutil.which('automake', path=self.env.get('PATH'))
                and shutil.which('glibtoolize', path=self.env.get('PATH'))
                and (hb_aclocal / 'ax_check_compile_flag.m4').is_file()):
            self.env['ACLOCAL_PATH'] = str(hb_aclocal)
            self.env['LIBTOOLIZE'] = shutil.which('glibtoolize', path=self.env.get('PATH'))
            return
        # MacPorts' base image lacks these vcpkg prerequisites. Keep them on
        # the cache volume so disposable guests do not need administrative installs.
        prefix = self.cache / 'tools/autotools'
        self.env['PATH'] = str(prefix / 'bin') + os.pathsep + self.env['PATH']
        self.env['ACLOCAL_PATH'] = str(prefix / 'share/aclocal')
        self.env['LIBTOOLIZE'] = str(prefix / 'bin/glibtoolize')
        self.record['autotools'] = {name: version for name, version, _ in AUTOTOOLS}
        for name, version, sha in AUTOTOOLS:
            marker = prefix / f'.{name}-{version}.complete'
            if marker.is_file():
                continue
            archive = self.cache / 'downloads' / f'{name}-{version}.tar.xz'
            download(f'https://ftp.gnu.org/gnu/{name}/{archive.name}', archive, sha)
            work = self.cache / 'autotools-buildtrees'
            work.mkdir(parents=True, exist_ok=True)
            source = work / f'{name}-{version}'
            if source.exists():
                shutil.rmtree(source)
            with tarfile.open(archive) as package:
                package.extractall(work, filter='data')
            configure = ['bash', source / 'configure', f'--prefix={prefix}']
            if name == 'libtool':
                configure += ['--program-prefix=g']
            self.run(configure, cwd=source)
            self.run(['make', f'-j{self.jobs}'], cwd=source)
            self.run(['make', 'install'], f'{name}-bootstrap', cwd=source)
            marker.touch()

    def _prepare_vcpkg(self):
        baseline = self.record['vcpkgBaseline']
        vcpkg = self.cache / ('vcpkg-' + baseline)
        binary = vcpkg / ('vcpkg.exe' if self.windows else 'vcpkg')
        if not (vcpkg / '.git').exists():
            self.run(['git', 'init', vcpkg])
            self.run(['git', '-C', vcpkg, 'remote', 'add', 'origin', 'https://github.com/microsoft/vcpkg.git'])
        if not binary.is_file():
            self.run(['git', '-C', vcpkg, 'fetch', '--depth', '1', 'origin', baseline])
            self.run(['git', '-C', vcpkg, 'checkout', '--detach', baseline])
            bootstrap = vcpkg / ('bootstrap-vcpkg.bat' if self.windows else 'bootstrap-vcpkg.sh')
            self.run((['cmd.exe', '/d', '/c', bootstrap] if self.windows else ['bash', bootstrap])
                     + ['-disableMetrics'])
        actual = subprocess.check_output(['git', '-C', vcpkg, 'rev-parse', 'HEAD'], text=True).strip()
        if actual != baseline:
            raise RuntimeError('Cached vcpkg checkout does not match the pinned baseline')
        self.env['VCPKG_ROOT'] = str(vcpkg)
        for name in ['downloads/vcpkg', 'vcpkg-binary', 'vcpkg-buildtrees', 'vcpkg-packages']:
            (self.cache / name).mkdir(parents=True, exist_ok=True)
        self.env['VCPKG_DOWNLOADS'] = str(self.cache / 'downloads/vcpkg')
        self.env['VCPKG_BINARY_SOURCES'] = f'clear;files,{self.cache / "vcpkg-binary"},readwrite'
        self.vcpkg_bin = binary
        self.toolchain = vcpkg / 'scripts/buildsystems/vcpkg.cmake'

    def _vcpkg_install(self, triplet, host_triplet, check_name, install_root=None):
        dest = ROOT / 'vcpkg_installed' if install_root is None else install_root
        self.run([self.vcpkg_bin, 'install', '--triplet', triplet,
                  f'--host-triplet={host_triplet}',
                  f'--x-manifest-root={ROOT}', f'--x-install-root={dest}',
                  f'--overlay-triplets={ROOT / "packaging/triplets"}',
                  f'--x-buildtrees-root={self.cache / "vcpkg-buildtrees"}',
                  f'--x-packages-root={self.cache / "vcpkg-packages"}'], check_name)

    def dependencies(self):
        self._prepare_vcpkg()
        keychain_src = self.cache / 'qtkeychain-source'
        if not self.arm64_only:
            self._vcpkg_install(self.triplet, self.triplet, 'dependency-install')
            args = [sys.executable, ROOT / 'scripts/build-keychain.py',
                    '--prefix', 'build-deps/install', '--build-dir', 'build-deps/qtkeychain',
                    '--source-dir', str(keychain_src), '--jobs', str(self.jobs)]
            if not self.windows:
                args += ['--arch', self.mac_host_arch]
            self.run(args, 'qtkeychain-build')

        if self.all_arches or self.arm64_only:
            self._vcpkg_install('arm64-windows', 'x64-windows', 'dependency-install-arm64',
                                install_root=ROOT / 'vcpkg_installed_arm64')
            arm_env = self.msvc_env('arm64')
            arm_env['QT_ROOT_DIR'] = str(self.qt_arm64_root)
            arm_env['CMAKE_PREFIX_PATH'] = str(self.qt_arm64_root)
            arm_env['PATH'] = str(self.qt_root / 'bin') + os.pathsep + arm_env['PATH']
            self.arm64_env = arm_env
            self.run([sys.executable, ROOT / 'scripts/build-keychain.py',
                      '--prefix', 'build-deps/install-arm64',
                      '--build-dir', 'build-deps/qtkeychain-arm64',
                      '--source-dir', str(keychain_src),
                      '--jobs', str(self.jobs),
                      '--cmake-arg=-DCMAKE_SYSTEM_NAME=Windows',
                      '--cmake-arg=-DCMAKE_SYSTEM_PROCESSOR=ARM64',
                      '--cmake-arg=-DCMAKE_C_COMPILER=cl',
                      '--cmake-arg=-DCMAKE_CXX_COMPILER=cl',
                      f'--cmake-arg=-DQt6_DIR={(self.qt_arm64_root / "lib/cmake/Qt6").as_posix()}',
                      f'--cmake-arg=-DQT_HOST_PATH={self.qt_root.as_posix()}'],
                     'qtkeychain-build-arm64', env=arm_env)

        if self.universal:
            self._vcpkg_install(self.mac_cross_triplet, self.triplet, 'dependency-install-cross',
                                install_root=ROOT / 'vcpkg_installed_cross')
            self.run([sys.executable, ROOT / 'scripts/build-keychain.py',
                      '--prefix', 'build-deps/install-cross',
                      '--build-dir', 'build-deps/qtkeychain-cross',
                      '--source-dir', str(keychain_src),
                      '--arch', self.mac_cross_arch, '--jobs', str(self.jobs)],
                     'qtkeychain-build-cross')

        self.record['qtKeychainRevision'] = subprocess.check_output(
            ['git', '-C', keychain_src, 'rev-parse', 'HEAD'], text=True).strip()

    def build(self):
        if not self.arm64_only:
            prefix = str(ROOT / 'build-deps/install') + ';' + str(self.qt_root)
            args = ['cmake', '-S', '.', '-B', 'build-release', '-G', 'Ninja',
                    '-DCMAKE_BUILD_TYPE=Release', f'-DCMAKE_TOOLCHAIN_FILE={self.toolchain}',
                    f'-DVCPKG_TARGET_TRIPLET={self.triplet}',
                    f'-DVCPKG_HOST_TRIPLET={self.triplet}', '-DVCPKG_MANIFEST_INSTALL=OFF',
                    f'-DVCPKG_OVERLAY_TRIPLETS={ROOT / "packaging/triplets"}',
                    f'-DVCPKG_INSTALLED_DIR={ROOT / "vcpkg_installed"}', f'-DCMAKE_PREFIX_PATH={prefix}']
            if not self.windows:
                args += [f'-DCMAKE_OSX_ARCHITECTURES={self.mac_host_arch}', '-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0']
            self.run(args, 'configure')
            self.run(['cmake', '--build', 'build-release', '--parallel', self.jobs], 'native-build')
            test_env = dict(self.env)
            if self.windows:
                test_env['PATH'] = os.pathsep.join([str(ROOT / 'vcpkg_installed' / self.triplet / 'bin'),
                    str(ROOT / 'build-deps/install/bin'), test_env['PATH']])
            self.run(['ctest', '--test-dir', 'build-release', '--output-on-failure', '--output-junit',
                      self.out / f'ctest.{self.name}.xml'], 'native-ctest', env=test_env)
            ssh_session = bool(os.environ.get('SSH_CONNECTION') or os.environ.get('SSH_CLIENT'))
            probe_exe = ROOT / ('build-release/keychain_probe.exe' if self.windows
                                else 'build-release/keychain_probe')
            if not (self.mac_arm64 or ssh_session):
                self.run([probe_exe], 'native-keychain-vault', env=test_env)
            else:
                probe = subprocess.run([str(probe_exe)], cwd=ROOT, env=test_env,
                                       timeout=30, capture_output=True, text=True)
                if probe.returncode not in (0, 77):
                    raise RuntimeError(f'keychain_probe failed ({probe.returncode}): {probe.stderr}')
                self.record['checks'].append({'name': 'native-keychain-vault', 'exit_code': probe.returncode,
                                              'note': 'optional-over-ssh' if probe.returncode == 77 else 'ok'})

        if self.all_arches or self.arm64_only:
            arm_prefix = (ROOT / 'build-deps/install-arm64').as_posix() + ';' + self.qt_arm64_root.as_posix()
            arm_args = ['cmake', '-S', '.', '-B', 'build-release-arm64', '-G', 'Ninja',
                        '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_TESTING=OFF',
                        '-DCMAKE_SYSTEM_NAME=Windows', '-DCMAKE_SYSTEM_PROCESSOR=ARM64',
                        '-DCMAKE_C_COMPILER=cl', '-DCMAKE_CXX_COMPILER=cl',
                        f'-DQt6_DIR={(self.qt_arm64_root / "lib/cmake/Qt6").as_posix()}',
                        f'-DQt6Keychain_DIR={(ROOT / "build-deps/install-arm64/lib/cmake/Qt6Keychain").as_posix()}',
                        f'-DQT_HOST_PATH={self.qt_root.as_posix()}',
                        f'-DCMAKE_TOOLCHAIN_FILE={self.toolchain.as_posix()}',
                        '-DVCPKG_TARGET_TRIPLET=arm64-windows',
                        '-DVCPKG_HOST_TRIPLET=x64-windows', '-DVCPKG_MANIFEST_INSTALL=OFF',
                        f'-DVCPKG_OVERLAY_TRIPLETS={(ROOT / "packaging/triplets").as_posix()}',
                        f'-DVCPKG_INSTALLED_DIR={(ROOT / "vcpkg_installed_arm64").as_posix()}',
                        f'-DCMAKE_PREFIX_PATH={arm_prefix}']
            self.run(arm_args, 'configure-arm64', env=self.arm64_env)
            self.run(['cmake', '--build', 'build-release-arm64', '--parallel', self.jobs],
                     'cross-build-arm64', env=self.arm64_env)

        if self.universal:
            cross_prefix = str(ROOT / 'build-deps/install-cross') + ';' + str(self.qt_root)
            cross_args = ['cmake', '-S', '.', '-B', 'build-release-cross', '-G', 'Ninja',
                          '-DCMAKE_BUILD_TYPE=Release', '-DBUILD_TESTING=OFF',
                          f'-DCMAKE_OSX_ARCHITECTURES={self.mac_cross_arch}', '-DCMAKE_OSX_DEPLOYMENT_TARGET=13.0',
                          f'-DCMAKE_TOOLCHAIN_FILE={self.toolchain}',
                          f'-DVCPKG_TARGET_TRIPLET={self.mac_cross_triplet}',
                          f'-DVCPKG_HOST_TRIPLET={self.triplet}', '-DVCPKG_MANIFEST_INSTALL=OFF',
                          f'-DVCPKG_OVERLAY_TRIPLETS={ROOT / "packaging/triplets"}',
                          f'-DVCPKG_INSTALLED_DIR={ROOT / "vcpkg_installed_cross"}',
                          f'-DCMAKE_PREFIX_PATH={cross_prefix}']
            self.run(cross_args, 'configure-cross')
            self.run(['cmake', '--build', 'build-release-cross', '--parallel', self.jobs],
                     'cross-build')

    def package(self):
        if self.windows:
            if not self.arm64_only:
                self.run(['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                          'scripts/package-windows.ps1', '-Arch', 'amd64', '-Triplet', self.triplet,
                          '-Makensis', self.env['AERIS_MAKENSIS']], 'windows-package-acceptance')
            if self.all_arches or self.arm64_only:
                self.run(['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                          'scripts/package-windows.ps1', '-Arch', 'arm64', '-Triplet', 'arm64-windows',
                          '-Makensis', self.env['AERIS_MAKENSIS'],
                          '-BuildDir', 'build-release-arm64',
                          '-KeychainDir', 'build-deps/install-arm64',
                          '-VcpkgInstalledDir', 'vcpkg_installed_arm64',
                          '-HostQtDir', str(self.qt_root),
                          '-SkipRuntimeSmoke'], 'windows-arm64-package-acceptance', env=self.arm64_env)
        elif self.universal:
            self.run(['bash', 'scripts/package-macos.sh', self.triplet], 'macos-host-bundle')
            cross_env = dict(self.env, BUILD_DIR='build-release-cross',
                             KEYCHAIN_DIR='build-deps/install-cross',
                             VCPKG_INSTALLED_DIR='vcpkg_installed_cross')
            self.run(['bash', 'scripts/package-macos.sh', self.mac_cross_triplet, '--cross'],
                     'macos-cross-bundle', env=cross_env)
            uni = ROOT / 'build-universal'
            if uni.exists():
                shutil.rmtree(uni)
            (uni / 'x64').mkdir(parents=True)
            (uni / 'arm64').mkdir(parents=True)
            self.run(['tar', '-xzf', 'release-assets/aeris_x64-osx-dynamic.app.tar.gz', '-C', uni / 'x64'])
            self.run(['tar', '-xzf', 'release-assets/aeris_arm64-osx-dynamic.app.tar.gz', '-C', uni / 'arm64'])
            merged = uni / 'Aeris.app'
            self.run([sys.executable, 'scripts/merge-macos.py',
                      uni / 'x64/aeris.app', uni / 'arm64/aeris.app', merged], 'macos-universal-merge')
            self.run([sys.executable, 'scripts/audit-macos.py', merged, '--arch', 'x86_64'], 'macos-universal-audit-x64')
            self.run([sys.executable, 'scripts/audit-macos.py', merged, '--arch', 'arm64'], 'macos-universal-audit-arm64')
            self.run(['codesign', '--verify', '--deep', '--strict', merged], 'macos-universal-codesign')
            clean_env = {k: v for k, v in self.env.items() if not k.startswith('DYLD_')}
            clean_env.update(
                PATH='/usr/bin:/bin:/usr/sbin:/sbin',
                QT_QPA_PLATFORM='offscreen',
                QT_PLUGIN_PATH=str(merged / 'Contents/PlugIns'),
                QT_QPA_PLATFORM_PLUGIN_PATH=str(merged / 'Contents/PlugIns/platforms'),
            )
            self.run([merged / 'Contents/MacOS/aeris', '--smoke-test'], 'macos-universal-smoke-offscreen', env=clean_env)
            if self.mac_arm64 and subprocess.run(['arch', '-x86_64', '/usr/bin/true'],
                                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
                self.run(['arch', '-x86_64', merged / 'Contents/MacOS/aeris', '--smoke-test'],
                         'macos-universal-smoke-rosetta-x64', env=clean_env)
            sbom = ROOT / 'release-assets/aeris_macos_universal.sbom.json'
            self.run(['syft', f'dir:{merged}', '-o', f'spdx-json={sbom}'], 'macos-universal-sbom')
            self.run([sys.executable, 'scripts/complete-sbom.py', sbom,
                      '--vcpkg', f'vcpkg_installed/{self.triplet}', '--build', 'build-release'])
            self.run([sys.executable, 'scripts/check-sbom.py', sbom])
            dmg_stage = uni / 'dmg'
            dmg_stage.mkdir(parents=True)
            self.run(['ditto', merged, dmg_stage / 'Aeris.app'])
            os.symlink('/Applications', dmg_stage / 'Applications')
            dmg = ROOT / 'release-assets/aeris_macos_universal.dmg'
            self.run(['hdiutil', 'create', '-volname', 'Aeris', '-srcfolder', dmg_stage,
                      '-ov', '-format', 'UDZO', dmg], 'macos-universal-dmg')
            mount = uni / 'mount'
            mount.mkdir()
            self.run(['hdiutil', 'attach', '-nobrowse', '-mountpoint', mount, dmg])
            try:
                mounted_app = mount / 'Aeris.app'
                self.run(['codesign', '--verify', '--deep', '--strict', mounted_app])
                mounted_offscreen = dict(clean_env, QT_QPA_PLATFORM='offscreen',
                                         QT_PLUGIN_PATH=str(mounted_app / 'Contents/PlugIns'),
                                         QT_QPA_PLATFORM_PLUGIN_PATH=str(mounted_app / 'Contents/PlugIns/platforms'))
                self.run([mounted_app / 'Contents/MacOS/aeris', '--smoke-test'],
                         'macos-universal-dmg-smoke-offscreen', env=mounted_offscreen)
                cocoa_env = dict(mounted_offscreen, QT_QPA_PLATFORM='cocoa')
                cocoa = subprocess.run([str(mounted_app / 'Contents/MacOS/aeris'), '--smoke-test'],
                                       cwd=ROOT, env=cocoa_env)
                self.record['checks'].append({'name': 'macos-universal-dmg-smoke-cocoa', 'exit_code': cocoa.returncode})
                if cocoa.returncode != 0 and not self.mac_arm64:
                    cocoa.check_returncode()
            finally:
                subprocess.run(['hdiutil', 'detach', str(mount)], check=False)
        else:
            self.run(['bash', 'scripts/package-macos.sh', self.triplet, '--dmg'], 'macos-package-acceptance')

    def execute(self):
        try:
            self.tools()
            self.qt()
            self.autotools()
            self.dependencies()
            self._export_offline_seed()
            self.build()
            self.package()
            dep_dir = 'build-release-arm64' if self.arm64_only else 'build-release'
            self.record['dependencies'] = json.loads((ROOT / dep_dir / 'dependencies.json').read_text())
            self.record['verified'] = True
        except Exception as error:
            self.record['error'] = str(error)
            raise
        finally:
            assets = ROOT / 'release-assets'
            if assets.is_dir():
                for path in assets.iterdir():
                    if path.is_file():
                        shutil.copy2(path, self.out / path.name)
            self.record['finished'] = datetime.datetime.now(datetime.timezone.utc).isoformat()
            self.record['artifacts'] = {p.name: digest(p) for p in self.out.iterdir() if p.is_file()}
            (self.out / f'build-provenance.local.{self.name}.json').write_text(
                json.dumps(self.record, indent=2) + '\n', encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--target', required=True, choices=('windows-x64', 'macos-x64', 'macos-arm64'))
    parser.add_argument('--jobs', type=int, help='Compiler jobs (default: Windows 2, macOS x64 1, macOS arm64 8)')
    parser.add_argument('--all-arches', action='store_true', help='Also cross-build Windows ARM64 packages on windows-x64')
    parser.add_argument('--arm64-only', action='store_true', help='Build only Windows ARM64 packages using cached/seeded x64 host tools')
    parser.add_argument('--export-offline-seed', action='store_true', help='Export vcpkg checkout, downloads, binary cache, and qtkeychain source for offline VM jobs')
    parser.add_argument('--universal', action='store_true', help='Build both x86_64 and arm64 slices and merge universal DMG on macOS')
    args = parser.parse_args()
    expected = 'win32' if args.target == 'windows-x64' else 'darwin'
    expected_arches = ('arm64', 'aarch64') if args.target == 'macos-arm64' else ('x86_64', 'amd64')
    if sys.platform != expected or platform.machine().lower() not in expected_arches:
        parser.error('Run this command on the matching native builder')
    default_jobs = 2 if args.target == 'windows-x64' else (8 if args.target == 'macos-arm64' else 1)
    jobs = args.jobs if args.jobs is not None else default_jobs
    if jobs < 1:
        parser.error('--jobs must be positive')
    os.chdir(ROOT)
    Build(args.target, jobs, all_arches=args.all_arches, universal=args.universal,
          arm64_only=args.arm64_only, export_offline_seed=args.export_offline_seed).execute()


if __name__ == '__main__':
    main()
