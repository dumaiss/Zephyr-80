#!/usr/bin/env python3
"""Compile, simulate and verify the board's two decoders before publishing fuses."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DESIGNS = {'IO_DECODER': 'Z80_IO_DECODE', 'MEM_DECODER': 'Z80_MEM_DECODE'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, help='Build one project source')
    parser.add_argument('--output', type=Path, help='Output directory for one source')
    args = parser.parse_args()
    if args.output and not args.source:
        parser.error('--output requires --source')
    sources = [args.source.resolve()] if args.source else [ROOT/'src'/f'{n}.pld' for n in DESIGNS]
    for source in sources:
        if source.stem not in DESIGNS or not source.is_file():
            parser.error(f'Unsupported or missing source: {source}')
        if source != ROOT/'src'/source.name:
            parser.error('Source must be one of this project\'s src files')

    default_shared = Path('C:/WinCUPL/Shared') if os.name == 'nt' else Path.home()/'.wine/drive_c/WinCUPL/Shared'
    shared = Path(os.environ.get('CUPL_SHARED') or str(default_shared))
    compiler = os.environ.get('CUPL') or str(shared/'cupl.exe')
    if not Path(compiler).is_file() and not shutil.which(compiler):
        raise RuntimeError(f'Compiler not found: {compiler}. Set CUPL_SHARED or CUPL.')
    env = {**os.environ, 'WINEDEBUG': '-all'}
    use_wine = os.name != 'nt' and compiler.lower().endswith('.exe')
    library = os.environ.get('CUPL_LIB')
    if not library:
        path = shared/'cupl.dl'
        if not path.is_file():
            raise RuntimeError(f'Device library missing: {path}. Set CUPL_SHARED or CUPL_LIB.')
        library = subprocess.check_output(['winepath', '-w', str(path)], env=env, text=True).strip() if use_wine else str(path.resolve())

    subprocess.run([sys.executable, str(ROOT/'validation/generate_vectors.py')], check=True)
    results = {}
    result_path = ROOT/'validation/build_results.json'
    if args.source and result_path.exists():
        results = json.loads(result_path.read_text())
    (ROOT/'programming').mkdir(exist_ok=True)
    for source in sources:
        name = DESIGNS[source.stem]
        declared = re.search(r'^\s*Name\s+([^;]+);', source.read_text(), re.M | re.I)
        if not declared or declared[1].strip() != name:
            raise RuntimeError(f'{source.name}: expected Name {name}')
        output = args.output.resolve() if args.output else ROOT/'build'/source.stem
        # Fail closed: no previous programming image may masquerade as a successful rebuild.
        published = ROOT/'programming'/f'{name}.jed'
        published.unlink(missing_ok=True)
        if output.exists():
            for old in output.glob('*.jed'):
                old.unlink()
        results[name] = {'compiled': False, 'simulated': False, 'status': 'building',
                         'source_sha256': hashlib.sha256(source.read_bytes()).hexdigest()}
        result_path.write_text(json.dumps(results, indent=2)+'\n')
        with tempfile.TemporaryDirectory(prefix='zpld-') as temp:
            work = Path(temp)
            # Use the logical design name in the temporary directory so SI, ABS,
            # simulator and compiler output basenames always agree.
            shutil.copy2(source, work/f'{name}.PLD')
            shutil.copy2(ROOT/'simulation'/f'{name}.SI', work/f'{name}.SI')
            def compile(flags, log):
                command = (['wine'] if use_wine else []) + [compiler, flags, library, 'g22v10', f'{name}.PLD']
                run = subprocess.run(command, cwd=work, env=env, capture_output=True, text=True)
                transcript = run.stdout + run.stderr
                (work/log).write_text(transcript)
                if run.returncode or 'Error Code = 0' not in transcript:
                    raise RuntimeError(transcript)
            try:
                compile('-jalxfnsu', 'simulate.log')
                si = (work/f'{name}.SI').read_text().split('VECTORS:\n', 1)[1]
                expected = [row for row in si.splitlines() if row and not row.startswith('/*')]
                actual = re.findall(r'^\s*\d+:\s+([C01HLZ]+)\s*$', (work/f'{name}.so').read_text(), re.M)
                if not expected or actual != expected:
                    raise RuntimeError(f'{name}: simulation output differs from expected vectors')
                compile('-jalxfnu', 'compile.log')
                jed = work/f'{name}.jed'
                if not jed.is_file() or b'QF5892' not in jed.read_bytes():
                    raise RuntimeError(f'{name}: valid 5892-fuse JEDEC was not generated')
                output.mkdir(parents=True, exist_ok=True)
                for item in work.iterdir():
                    shutil.copy2(item, output/item.name)
                shutil.copy2(jed, published)
                results[name].update(compiled=True, simulated=True, status='passed', vectors=len(actual),
                                     device='g22v10', fuses=5892,
                                     jedec_sha256=hashlib.sha256(jed.read_bytes()).hexdigest())
            except Exception as error:
                output.mkdir(parents=True, exist_ok=True)
                for log in work.iterdir():
                    if log.suffix.lower() in ('.log', '.lst', '.so'):
                        shutil.copy2(log, output/log.name)
                results[name].update(status='failed', error=str(error))
                result_path.write_text(json.dumps(results, indent=2)+'\n')
                raise
        result_path.write_text(json.dumps(results, indent=2)+'\n')
        print(f'{source.name}: compiled, {len(actual)} vectors passed; {published}')


if __name__ == '__main__':
    try:
        main()
    except (RuntimeError, OSError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
