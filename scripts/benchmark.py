#!/usr/bin/env python3
"""Linux process measurements, with synthetic session secrets and an isolated data directory."""
import argparse
import json
import os
import platform
import re
import subprocess
import tempfile
import time
from pathlib import Path


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', default='build-release')
    args = parser.parse_args()

    build = Path(args.build).resolve()
    cpu = next(
        (line.split(':', 1)[1].strip()
         for line in Path('/proc/cpuinfo').read_text(encoding='utf-8').splitlines()
         if line.startswith('model name')),
        'unknown',
    )
    display_backend = (
        'wayland' if os.environ.get('WAYLAND_DISPLAY')
        else ('x11' if os.environ.get('DISPLAY') else 'headless')
    )
    result = {
        'platform': platform.platform(),
        'cpu': cpu,
        'uiToolkit': 'nuski',
        'displayBackend': display_backend,
    }

    with tempfile.TemporaryDirectory(prefix='aeris-benchmark-') as tmpdir:
        env = dict(os.environ, XDG_DATA_HOME=tmpdir, XDG_CONFIG_HOME=tmpdir)
        brands_pak = build / 'brands.pak'
        if brands_pak.is_file():
            env['AERIS_BRANDS_PAK'] = str(brands_pak)

        starts = []
        for _ in range(6):
            proc = subprocess.run(
                [str(build / 'aeris'), '--startup-report', '--smoke-test'],
                env=env,
                text=True,
                capture_output=True,
                check=True,
            )
            match = re.search(r'Startup ready: (\d+) ms', proc.stderr)
            if not match:
                raise SystemExit(f'Missing startup timing in stderr: {proc.stderr!r}')
            starts.append(int(match.group(1)))
        result['emptyWarmStartupMs'] = starts[1:]

        child = subprocess.Popen(
            [str(build / 'bench_session')],
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
        )
        ready = child.stdout.readline().strip()
        result['thousandAccountLoadAndShowMs'] = int(ready.split()[1])

        def sample():
            fields = Path(f'/proc/{child.pid}/stat').read_text(encoding='utf-8').split()
            ticks = int(fields[13]) + int(fields[14])
            status = Path(f'/proc/{child.pid}/status').read_text(encoding='utf-8')
            rss = int(re.search(r'VmRSS:\s+(\d+)', status).group(1))
            return ticks, rss

        time.sleep(1)
        before, _ = sample()
        start = time.monotonic()
        rss_samples = []
        for _ in range(5):
            time.sleep(1)
            ticks, mem = sample()
            rss_samples.append(mem)
        elapsed = time.monotonic() - start
        result['thousandAccountIdleCpuPercent'] = round(
            (ticks - before) / os.sysconf('SC_CLK_TCK') / elapsed * 100, 3
        )
        result['thousandAccountRssKiB'] = max(rss_samples)
        child.wait(timeout=10)

        filtering = subprocess.run(
            [str(build / 'test_ui'), 'filtering'],
            env=env,
            text=True,
            capture_output=True,
            check=True,
        )
        filter_match = re.search(r'Filtering 1000 entries: ([0-9.]+) ms', filtering.stdout)
        if not filter_match:
            raise SystemExit(f'Missing filter timing in stdout: {filtering.stdout!r}')
        result['filter1000Ms'] = float(filter_match.group(1))

    result['credentialBackend'] = (
        'in-memory test credential backend for 1000-account session; production keyring latency excluded'
    )
    result['executableBytes'] = (build / 'aeris').stat().st_size
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
