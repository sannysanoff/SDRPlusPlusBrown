from pathlib import Path
from datetime import datetime, timezone
from html.parser import HTMLParser
import argparse
import hashlib
import html
import importlib.util
import json
import re
import subprocess
import time

DOC_ROOT = 'docs/functional-specification/'
VOID = {'area', 'base', 'br', 'col', 'embed', 'hr', 'img', 'input', 'link', 'meta', 'param', 'source', 'track', 'wbr'}
FORBIDDEN = [
    ('ticket_key', r'\bINT[-_ ]?\d+\b'),
    ('source_path', r'\b(?:core|source_modules|decoder_modules|misc_modules)/[A-Za-z0-9_./-]+'),
    ('source_file', r'\b[A-Za-z0-9_.-]+\.(?:cpp|cc|cxx|h|hpp|c)\b'),
    ('condition_row', r'\b\d+\s*·\s*(?:if|else|case|default|ternary|for|while)\b'),
    ('register', r'(?i)(?:condition-source|data-file-basis|preprocessor conditions?|inventory-only|37,212|33,950|3,262|3,190|3,307|858 files|790 files|68 files)'),
    ('network_literal', r'(?i)(?:localhost|127\.0\.0\.1|https?://|(?:\d{1,3}\.){3}\d{1,3}|\bport\s*\d+)'),
    ('cli_flag', r'(?<!\w)--[A-Za-z][A-Za-z0-9_-]*'),
]


def git(repo, *args):
    return subprocess.check_output(['git', '-C', str(repo), *args], text=True).strip()


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def esc(value):
    return html.escape(str(value), quote=True)


def norm(value):
    return re.sub(r'\s+', ' ', html.unescape(str(value))).strip()


def visible(fragment):
    return norm(re.sub(r'<[^>]+>', ' ', fragment))


def section(document, cls, fid):
    match = re.search(r'<section class="' + re.escape(cls) + r'" id="' + re.escape(fid) + r'"[^>]*>(.*?)</section>', document, re.S)
    return match.group(1) if match else ''


class Balance(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.stack = []
        self.errors = []

    def handle_starttag(self, tag, attrs):
        if tag not in VOID:
            self.stack.append(tag)

    def handle_endtag(self, tag):
        if not self.stack or self.stack[-1] != tag:
            self.errors.append('unexpected closing tag ' + tag)
            return
        self.stack.pop()


def markup_errors(document):
    parser = Balance()
    parser.feed(document)
    parser.close()
    errors = list(parser.errors)
    if parser.stack:
        errors.append('unclosed tags: ' + ','.join(parser.stack))
    return errors


def self_containment_errors(document):
    errors = []
    external = re.findall(r'<(?:script|link|img|iframe|video|audio|source|object|embed)\b[^>]*>', document, re.I)
    if external:
        errors.append('external-capable HTML elements: ' + json.dumps(external[:5]))
    for value in re.findall(r'\bhref="([^"]+)"', document, re.I):
        if not value.startswith('#'):
            errors.append('non-anchor href: ' + value)
    for value in re.findall(r'\bsrc="([^"]+)"', document, re.I):
        errors.append('src attribute: ' + value)
    if '@import' in document or 'url(' in document:
        errors.append('CSS import or url() dependency')
    return errors


def sanitation_hits(text):
    hits = {}
    for name, pattern in FORBIDDEN:
        values = re.findall(pattern, text)
        if values:
            hits[name] = values[:8]
    return hits


def load_generator(base):
    path = base / 'work/hierarchical/build_guide.py'
    spec = importlib.util.spec_from_file_location('hierarchical_guide_builder', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def plain_feature_bodies(text, expected):
    matches = list(re.finditer(r'(?m)^FEATURE (\d{3}) — ([^\n]+)$', text))
    actual = [int(match.group(1)) for match in matches]
    if actual != expected:
        raise ValueError('plain-text feature headings differ: ' + json.dumps(actual))
    bodies = {}
    for match in matches:
        boundary = re.search(r'(?m)^(?:FEATURE \d{3} —|CHAPTER \d{3} —|INTEGRATION APPENDIX)', text[match.end():])
        end = match.end() + boundary.start() if boundary else len(text)
        bodies[int(match.group(1))] = text[match.end():end].strip()
    return bodies


def html_feature_body(document, index, name):
    body = visible(section(document, 'feature', f'feature-{index:03d}'))
    prefix = f'{index:03d} — {name}'
    if not body.startswith(prefix):
        raise ValueError(f'HTML feature heading mismatch at {index}: {body[:100]}')
    return body[len(prefix):].strip()


def table(headers, rows):
    out = ['<table><thead><tr>' + ''.join('<th>' + esc(value) + '</th>' for value in headers) + '</tr></thead><tbody>']
    for row in rows:
        out.append('<tr>' + ''.join('<td>' + esc(value) + '</td>' for value in row) + '</tr>')
    out.append('</tbody></table>')
    return ''.join(out)


def delta(before, after):
    if isinstance(before, (int, float)) and isinstance(after, (int, float)):
        return f'{after - before:+,}'
    return 'n/a'


class Validation:
    def __init__(self):
        self.errors = []
        self.stages = []
        self.artifacts = []

    @property
    def status(self):
        return 'PASS' if not self.errors else 'FAIL'

    def fail(self, stage, message, details=None):
        item = {'stage': stage, 'error': message}
        if details is not None:
            item['details'] = details
        self.errors.append(item)

    def stage(self, name, function):
        started = time.monotonic()
        before = len(self.errors)
        try:
            result = function()
        except Exception as error:
            self.fail(name, type(error).__name__ + ': ' + str(error))
            result = None
        self.stages.append({'name': name, 'duration_seconds': round(time.monotonic() - started, 6), 'status': 'PASS' if len(self.errors) == before else 'FAIL'})
        return result


def failure_report(errors, metrics):
    body = json.dumps({'errors': errors, 'metrics': metrics}, ensure_ascii=False)
    return '<!doctype html><html lang="en"><head><meta charset="utf-8"><style>body{font:14px Arial,sans-serif;margin:24px}pre{white-space:pre-wrap}</style></head><body><main><h1>FAIL</h1><p>Report finalization did not complete.</p><pre>' + esc(body) + '</pre></main></body></html>'


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--repo', type=Path, required=True)
    parser.add_argument('--base', type=Path, required=True)
    parser.add_argument('--branch', required=True)
    parser.add_argument('--report', type=Path, required=True)
    args = parser.parse_args()
    started = time.monotonic()
    v = Validation()
    results = {}
    final = args.base / 'final/documentation'
    index = final / 'index.html'
    plain = final / 'specification.txt'
    user_text = args.base / 'final/user-facing-documentation.txt'
    final_readme = final / 'README.md'
    repo_readme = args.repo / DOC_ROOT / 'README.md'
    repo_plain = args.repo / DOC_ROOT / 'specification.txt'
    log_path = args.base / 'work/hierarchical/validation-log.jsonl'
    report_path = args.report
    archive = args.base / 'work/archive/pre-correction/index.html'

    def source_coverage():
        features = json.loads((args.base / 'internal/features-analysis.json').read_text())
        expected = [index for index in range(len(features)) if index != 60]
        if len(features) != 67 or len(expected) != 66:
            v.fail('source_coverage', 'catalog count mismatch', {'catalog': len(features), 'expected': len(expected)})
        excluded = [index for index, item in enumerate(features) if 'websdr' in item['name'].lower() or 'kiwisdr' in item['name'].lower()]
        if excluded != [60]:
            v.fail('source_coverage', 'WebSDR/KiwiSDR exclusion mismatch', excluded)
        generator = load_generator(args.base)
        sections = generator.extract_sections()
        if set(sections) != set(expected) or len(sections) != 66:
            v.fail('source_coverage', 'source narrative coverage mismatch', sorted(set(expected) - set(sections)))
        for index in expected:
            if sections[index][0] != features[index]['name']:
                v.fail('source_coverage', 'feature name mismatch', index)
        required = [
            ['signal chain', 'vfo', 'sample rate', 'arithmetic'],
            ['application state', 'audio', 'remote control'],
            ['output contracts', 'decoder'],
            ['brown audio', 'microphone', 'transmit'],
        ]
        integration_bytes = 0
        if len(generator.INTEGRATION_CHAPTERS) != len(required):
            v.fail('source_coverage', 'integration appendix population differs', {'chapters': len(generator.INTEGRATION_CHAPTERS), 'required': len(required)})
        for number, ((title, filename), terms) in enumerate(zip(generator.INTEGRATION_CHAPTERS, required), 1):
            path = generator.INTEGRATION_DIR / filename
            if not path.exists():
                v.fail('source_coverage', 'integration appendix missing', str(path))
                continue
            data = path.read_text()
            integration_bytes += path.stat().st_size
            if path.stat().st_size < 20000 or not data.startswith('INTEGRATION APPENDIX'):
                v.fail('source_coverage', 'integration appendix is incomplete', str(path))
            lowered = data.lower()
            missing = [term for term in terms if term not in lowered]
            if missing:
                v.fail('source_coverage', 'integration appendix lacks required cross-feature content', {'file': filename, 'missing': missing})
        deep_bytes = sum(path.stat().st_size for path in (args.base / 'work/hierarchical/deep').glob('*.txt'))
        first_pass_bytes = sum(path.stat().st_size for path in (args.base / 'work/hierarchical/narrative').glob('*.txt'))
        return {'features': features, 'expected': expected, 'sections': sections, 'generator': generator, 'deep_bytes': deep_bytes, 'integration_bytes': integration_bytes, 'first_pass_bytes': first_pass_bytes}

    results['source_coverage'] = v.stage('source_coverage', source_coverage)

    def repository_scope():
        branch = git(args.repo, 'branch', '--show-current')
        head = git(args.repo, 'rev-parse', 'HEAD')
        status = git(args.repo, 'status', '--porcelain')
        remote_line = git(args.repo, 'ls-remote', '--heads', 'origin', args.branch)
        remote = remote_line.split()[0] if remote_line else ''
        changed = git(args.repo, 'diff', '--name-only', 'origin/master').splitlines()
        outside = [path for path in changed if not path.startswith(DOC_ROOT)]
        if branch != args.branch:
            v.fail('repository_scope', 'checked-out branch differs', branch)
        if status:
            v.fail('repository_scope', 'working tree is not clean', status)
        if not remote:
            v.fail('repository_scope', 'remote branch was not found', args.branch)
        elif remote != head:
            v.fail('repository_scope', 'remote branch tip differs from HEAD', {'remote': remote, 'head': head})
        if outside:
            v.fail('repository_scope', 'non-documentation files changed', outside)
        return {'branch': branch, 'head': head, 'remote': remote, 'status': status, 'changed': changed}

    results['repository_scope'] = v.stage('repository_scope', repository_scope)

    def html_structure():
        document = index.read_text()
        size = index.stat().st_size
        if not 1000000 <= size <= 1200000:
            v.fail('html_structure', 'HTML size outside 1–1.2 MB', size)
        coverage = results['source_coverage']
        expected_ids = [f'feature-{index:03d}' for index in coverage['expected']]
        actual_ids = re.findall(r'<section class="feature" id="(feature-\d{3})"', document)
        if actual_ids != expected_ids:
            v.fail('html_structure', 'feature section coverage mismatch', {'actual': actual_ids, 'expected': expected_ids})
        ids = re.findall(r'\bid="([^"]+)"', document)
        duplicates = sorted({value for value in ids if ids.count(value) > 1})
        if duplicates:
            v.fail('html_structure', 'duplicate HTML ids', duplicates)
        broken = sorted({target for target in re.findall(r'href="#([^"]+)"', document) if target not in ids})
        if broken:
            v.fail('html_structure', 'broken internal anchors', broken)
        external = self_containment_errors(document)
        if external:
            v.fail('html_structure', 'HTML is not self-contained', external)
        imbalance = markup_errors(document)
        if imbalance:
            v.fail('html_structure', 'unbalanced HTML markup', imbalance)
        text = visible(document)
        required_text = ['100 kHz', 'not a measured benchmark', 'arithmetic estimates', 'Hermes Lite 2', 'Airspy', 'RTL-SDR', 'Brown Audio', 'microphone', 'transmit']
        missing = [value for value in required_text if value not in text]
        if missing:
            v.fail('html_structure', 'required user capability or estimate label missing', missing)
        chapter_ids = [f'chapter-{indices[0]:03d}' for _, indices, _ in coverage['generator'].CHAPTERS]
        integration_ids = [filename.removesuffix('.txt') for _, filename in coverage['generator'].INTEGRATION_CHAPTERS]
        if len(chapter_ids) != 7 or any(target not in ids for target in chapter_ids + integration_ids):
            v.fail('html_structure', 'chapter or integration anchor missing')
        return {'document': document, 'size': size, 'sha256': digest(index), 'features': actual_ids, 'text': text, 'ids': ids}

    results['html_structure'] = v.stage('html_structure', html_structure)

    def plain_text():
        document = results['html_structure']['document']
        coverage = results['source_coverage']
        text = plain.read_text()
        if plain.read_bytes() != user_text.read_bytes():
            v.fail('plain_text', 'plain-text handoff copies differ')
        if re.search(r'<[^>]+>', text):
            v.fail('plain_text', 'HTML fragment in plain text')
        expected = coverage['expected']
        headings = re.findall(r'(?m)^FEATURE (\d{3}) — ([^\n]+)$', text)
        expected_headings = [(f'{index:03d}', coverage['features'][index]['name']) for index in expected]
        if headings != expected_headings:
            v.fail('plain_text', 'plain-text feature names differ', {'actual': headings[:8], 'expected': expected_headings[:8]})
        bodies = plain_feature_bodies(text, expected)
        mismatches = []
        for index in expected:
            name = coverage['features'][index]['name']
            try:
                left = norm(html_feature_body(document, index, name))
                right = norm(bodies[index])
            except Exception as error:
                mismatches.append({'index': index, 'error': str(error)})
                continue
            if left != right:
                mismatches.append({'index': index, 'html_chars': len(left), 'plain_chars': len(right), 'html_start': left[:120], 'plain_start': right[:120]})
        if mismatches:
            v.fail('plain_text', 'HTML/plain feature bodies differ', mismatches[:8])
        chapters = len(re.findall(r'(?m)^CHAPTER \d{3} —', text))
        integrations = len(re.findall(r'(?m)^INTEGRATION APPENDIX \d{2}:', text))
        if chapters != 7 or integrations != 4:
            v.fail('plain_text', 'plain-text chapter/appendix count mismatch', {'chapters': chapters, 'integrations': integrations})
        return {'bytes': plain.stat().st_size, 'sha256': digest(plain), 'feature_headings': len(bodies), 'chapters': chapters, 'integrations': integrations}

    results['plain_text'] = v.stage('plain_text', plain_text)

    def sanitation():
        coverage = results['source_coverage']
        artifacts = [
            ('final HTML', results['html_structure']['text']),
            ('final plain text', plain.read_text()),
            ('final README', final_readme.read_text()),
            ('repository README', repo_readme.read_text()),
            ('repository plain text', repo_plain.read_text()),
        ]
        for name, text in artifacts:
            hits = sanitation_hits(text)
            if hits:
                v.fail('sanitation', 'internal implementation traceability remains', {'artifact': name, 'hits': hits})
        return {'artifacts': len(artifacts)}

    results['sanitation'] = v.stage('sanitation', sanitation)

    def before_after():
        if not archive.exists():
            v.fail('before_after', 'archived comparison artifact missing', str(archive))
            return {}
        before_document = archive.read_text()
        before_text = visible(before_document)
        after_document = results['html_structure']['document']
        after_text = results['html_structure']['text']
        samples = []
        for label, pattern in [
            ('file-basis occurrences', r'data-file-basis='),
            ('condition-source rows', r'<p class="condition-source">'),
            ('hard-coded audio-rate divisor', r'hard-coded 48000'),
            ('full-band estimate disclaimer', r'not a measured benchmark'),
        ]:
            before = len(re.findall(pattern, before_document if label != 'full-band estimate disclaimer' else before_text))
            after = len(re.findall(pattern, after_document if label != 'full-band estimate disclaimer' else after_text))
            samples.append({'sample': label, 'before': before, 'after': after, 'delta': delta(before, after)})
        coverage = results['source_coverage']
        after_source_bytes = coverage['deep_bytes'] + coverage['integration_bytes']
        counts = {
            'before_html_bytes': archive.stat().st_size,
            'after_html_bytes': results['html_structure']['size'],
            'before_first_pass_bytes': coverage['first_pass_bytes'],
            'after_source_bytes': after_source_bytes,
            'before_features': len(re.findall(r'<section class="feature" id="', before_document)),
            'after_features': len(results['html_structure']['features']),
        }
        return {'samples': samples, 'counts': counts}

    results['before_after'] = v.stage('before_after', before_after)

    def artifacts():
        paths = [index, plain, user_text, final_readme, repo_readme, repo_plain, args.repo / DOC_ROOT / 'validate_specification.py', args.repo / DOC_ROOT / 'test_validate_specification.py']
        if plain.read_bytes() != user_text.read_bytes():
            v.fail('artifacts', 'plain-text handoff copies differ')
        for path in [repo_readme, repo_plain]:
            text = path.read_text()
            if str(final) not in text or '66 user features' not in text:
                v.fail('artifacts', 'repository documentation is not a synchronized handoff pointer', str(path))
        for path in paths:
            if not path.exists():
                v.fail('artifacts', 'artifact missing', str(path))
                continue
            v.artifacts.append({'path': str(path), 'bytes': path.stat().st_size, 'sha256': digest(path)})
        metrics_path = args.base / 'work/hierarchical/build-metrics.json'
        metrics = json.loads(metrics_path.read_text())
        if metrics.get('html_bytes') != results['html_structure']['size'] or metrics.get('html_sha256') != results['html_structure']['sha256']:
            v.fail('artifacts', 'generator metrics do not match final HTML')
        v.artifacts.append({'path': str(metrics_path), 'bytes': metrics_path.stat().st_size, 'sha256': digest(metrics_path)})
        return {'files': len(v.artifacts)}

    results['artifacts'] = v.stage('artifacts', artifacts)

    previous = []
    if log_path.exists():
        try:
            previous = [json.loads(line) for line in log_path.read_text().splitlines() if line.strip()]
        except Exception as error:
            v.fail('retry_accounting', 'validation log could not be read', str(error))
    previous = [item for item in previous if item.get('report_path') == str(args.report)]
    attempts = len(previous) + 1
    retries = len(previous)
    head = results['repository_scope']['head'] if results['repository_scope'] else ''
    branch = results['repository_scope']['branch'] if results['repository_scope'] else args.branch
    coverage = results['source_coverage'] or {}
    artifact = results['html_structure'] or {}
    before = results['before_after'] or {}
    plain_result = results['plain_text'] or {}
    validation_wall = round(time.monotonic() - started, 6)

    def render_report(report_seconds=0, outer_wall=validation_wall):
        status = v.status
        count_rows = [
            ['Catalog entries', '67', '66 included + 1 excluded', '1 exclusion', 'WebSDR/Multi-receiver view remains excluded'],
            ['Source narrative bytes', f"{coverage.get('first_pass_bytes', 0):,}", f"{coverage.get('deep_bytes', 0) + coverage.get('integration_bytes', 0):,}", delta(coverage.get('first_pass_bytes'), coverage.get('deep_bytes', 0) + coverage.get('integration_bytes', 0)), 'First-pass narratives → expanded narratives + four appendices'],
            ['Feature sections', str(before.get('counts', {}).get('before_features', 'missing')), str(len(artifact.get('features', []))), delta(before.get('counts', {}).get('before_features'), len(artifact.get('features', []))), '66 user features; CW remains one feature'],
            ['HTML bytes', f"{before.get('counts', {}).get('before_html_bytes', 0):,}", f"{artifact.get('size', 0):,}", delta(before.get('counts', {}).get('before_html_bytes'), artifact.get('size')), 'Self-contained hierarchical guide'],
            ['Plain-text bytes', 'n/a', f"{plain_result.get('bytes', 0):,}", 'n/a', 'Markup-free conversion; no padding added'],
            ['Integration appendices', '0', '4', '+4', 'Cross-feature signal chain, application, decoder, input/audio/TX'],
        ]
        sample_rows = [[item['sample'], item['before'], item['after'], item['delta']] for item in before.get('samples', [])]
        stage_rows = [[item['name'], item['status'], f"{item['duration_seconds']:.6f} s"] for item in v.stages]
        artifact_rows = [[item['path'], f"{item['bytes']:,}", item['sha256']] for item in v.artifacts]
        previous_failures = [{'attempt': item.get('attempt'), 'status': item.get('status'), 'errors': item.get('errors', [])} for item in previous if item.get('status') != 'PASS']
        command = 'python3 docs/functional-specification/validate_specification.py --repo ' + str(args.repo) + ' --base ' + str(args.base) + ' --branch ' + args.branch + ' --report ' + str(args.report)
        observations = [
            ('Current errors', json.dumps(v.errors, ensure_ascii=False)),
            ('Previous failed runs', json.dumps(previous_failures, ensure_ascii=False)),
            ('Attempts / retries', f'{attempts} / {retries} for this exact report path'),
            ('Wall durations', f'Validation wall={validation_wall:.6f} s; report stage={report_seconds:.6f} s; outer through first report write={outer_wall:.6f} s'),
            ('Skips', 'Application build, deployment, runtime/end-to-end tests, database and live-environment checks: n/a for documentation-only work'),
            ('Tables affected', 'n/a — documentation-only'),
            ('Application source changes', '0'),
            ('Data quality', 'Static artifact, coverage, anchor, self-containment and plain-text checks only. Full-band CW figures are arithmetic planning estimates, not measured benchmarks. No runtime branch coverage is claimed.'),
        ]
        css = ':root{color-scheme:light}body{margin:0;background:#f8fafc;color:#172033;font:14px/1.45 Arial,Helvetica,sans-serif}main{max-width:1500px;margin:0 auto;padding:24px}h1,h2,h3{color:#075985}table{border-collapse:collapse;width:100%;margin:8px 0 16px}th,td{border:1px solid #cbd5e1;padding:6px;text-align:left;vertical-align:top}th{background:#e2e8f0}.pass{color:#166534;font-weight:bold}.fail{color:#b91c1c;font-weight:bold}td{overflow-wrap:anywhere}.meta{color:#475569}'
        out = ['<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>SDR++ Brown hierarchical guide validation report</title><style>' + css + '</style></head><body><main>']
        out.append('<h1>SDR++ Brown hierarchical guide validation report</h1><p class="meta">' + esc(status) + ' · validation wall ' + f'{validation_wall:.6f}' + ' s · report stage ' + f'{report_seconds:.6f}' + ' s · attempts ' + str(attempts) + ' · retries ' + str(retries) + '</p>')
        metadata = [
            ('Repository', str(args.repo)), ('Branch', branch), ('HEAD', head), ('Remote branch tip', results['repository_scope'].get('remote', '') if results['repository_scope'] else ''), ('Report', str(args.report)),
            ('Final HTML', str(index)), ('Plain text', str(plain)), ('Generated UTC', datetime.now(timezone.utc).isoformat()),
            ('Command', command), ('Changed files', ', '.join(results['repository_scope'].get('changed', []) if results['repository_scope'] else [])),
        ]
        out.append('<h2>Run metadata</h2>' + table(['Field', 'Value'], metadata))
        out.append('<h2>Headline counts</h2>' + table(['Measure', 'Count in / before', 'Count out / after', 'Delta', 'Assessment'], count_rows))
        out.append('<h2>Concrete before/after samples</h2>' + table(['Sample', 'Before', 'After', 'Delta'], sample_rows))
        out.append('<h2>Validation stages</h2>' + table(['Stage', 'Status', 'Duration'], stage_rows))
        out.append('<h2>Artifacts and SHA-256</h2>' + table(['Path', 'Bytes', 'SHA-256'], artifact_rows))
        out.append('<h2>Errors, retries, skips and data quality</h2>' + table(['Observation', 'Value'], observations))
        out.append('</main></body></html>')
        return ''.join(out)

    report_started = time.monotonic()
    initial = render_report()
    report_problems = self_containment_errors(initial) + markup_errors(initial)
    if report_problems:
        v.fail('report', 'report is not self-contained or balanced', report_problems)
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(initial)
    report_seconds = round(time.monotonic() - report_started, 6)
    v.stages.append({'name': 'report', 'duration_seconds': report_seconds, 'status': 'PASS' if not report_problems else 'FAIL'})
    outer_wall = round(time.monotonic() - started, 6)
    report_path.write_text(render_report(report_seconds, outer_wall))
    run = {'timestamp_utc': datetime.now(timezone.utc).isoformat(), 'status': v.status, 'branch': branch, 'head': head, 'remote': results['repository_scope'].get('remote', '') if results['repository_scope'] else '', 'report_path': str(args.report), 'attempt': attempts, 'retries': retries, 'wall_seconds': validation_wall, 'report_stage_seconds': report_seconds, 'outer_wall_seconds': outer_wall, 'errors': v.errors}
    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open('a') as handle:
        handle.write(json.dumps(run, ensure_ascii=False) + '\n')
    process_wall = round(time.monotonic() - started, 6)
    print(json.dumps({'status': v.status, 'report': str(args.report), 'head': head, 'branch': branch, 'attempts': attempts, 'retries': retries, 'validation_wall_seconds': validation_wall, 'report_stage_seconds': report_seconds, 'outer_wall_seconds': outer_wall, 'process_wall_seconds': process_wall, 'html_bytes': artifact.get('size'), 'plain_text_bytes': plain_result.get('bytes'), 'features': len(artifact.get('features', [])), 'errors': v.errors, 'stages': v.stages}, ensure_ascii=False, indent=2))
    raise SystemExit(0 if not v.errors else 1)


if __name__ == '__main__':
    main()
