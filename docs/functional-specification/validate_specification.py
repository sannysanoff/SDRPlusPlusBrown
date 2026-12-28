from pathlib import Path
from datetime import datetime, timezone
from html.parser import HTMLParser
import argparse
import hashlib
import html
import importlib.util
import json
import re
import shlex
import subprocess
import time

DOC_ROOT = 'docs/functional-specification/'
REVIEWED_MERGE_BASE = 'f9e7f8c03c1f8ff4568c94187c3842a80f320dcb'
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
REVIEWED_NON_FEATURE_HASHES = {
    'quick-start/scope/dependencies/chapter-intro': 'cfd0771033489d5b786740c1339a2530ae58b4d312423d962d65e7e0ec170c4d',
    'generator-template': '6871839fcf3becdd120eba278c22384eba04467af01aab75dfc7a7e2a391f786',
    'integration-01': '0ba86aacefb5016f1f314c617ab94232b8832a0bd0daef4dbcc6b0e88752bf64',
    'integration-02': '625185e6fb0af57b6529710e4991a04598ed89e5595977111b17a30bcee6ac87',
    'integration-03': '9325fe0a90cfc3ff48ed1d05b2b7154a1443bdf509e43f336ffb27024f91b303',
    'integration-04': '51e4a07f170995536577206b703b632bab9eac810c9708182df422246754ad21',
}


def git(repo, *args):
    return subprocess.check_output(['git', '-C', str(repo), *args], text=True).strip()


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def esc(value):
    return html.escape(str(value), quote=True)


def norm(value):
    return re.sub(r'\s+', ' ', str(value)).strip()


EXTERNAL_TAGS = {'script', 'link', 'img', 'iframe', 'video', 'audio', 'source', 'object', 'embed'}


class DocumentParser(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.root = {'tag': '#root', 'attrs': {}, 'children': []}
        self.stack = [self.root]
        self.errors = []
        self.ids = []
        self.hrefs = []
        self.srcs = []
        self.external = []
        self.css = []

    def handle_starttag(self, tag, attrs):
        names = [name for name, _ in attrs]
        duplicates = sorted({name for name in names if names.count(name) > 1})
        if duplicates:
            self.errors.append(f'duplicate attributes on <{tag}>: {",".join(duplicates)}')
        node = {'tag': tag, 'attrs': dict(attrs), 'children': []}
        self.stack[-1]['children'].append(node)
        for name, value in attrs:
            value = value or ''
            if name == 'id':
                self.ids.append(value)
            elif name == 'href':
                self.hrefs.append(value)
            elif name == 'src':
                self.srcs.append(value)
        if tag in EXTERNAL_TAGS:
            self.external.append(tag)
        if tag not in VOID:
            self.stack.append(node)

    def handle_startendtag(self, tag, attrs):
        self.handle_starttag(tag, attrs)
        if tag not in VOID:
            self.handle_endtag(tag)

    def handle_endtag(self, tag):
        if len(self.stack) == 1 or self.stack[-1]['tag'] != tag:
            self.errors.append('unexpected closing tag ' + tag)
            return
        self.stack.pop()

    def handle_data(self, data):
        self.stack[-1]['children'].append(data)
        if self.stack[-1]['tag'] == 'style':
            self.css.append(data)

    def handle_comment(self, data):
        if re.search(r'<\s*(?:section|a|script|link|img|iframe|video|audio|source|object|embed)\b', data, re.I):
            self.errors.append('commented-out markup: ' + data[:120])

    def close(self):
        super().close()
        if len(self.stack) > 1:
            self.errors.append('unclosed tags: ' + ','.join(node['tag'] for node in self.stack[1:]))

    @property
    def feature_ids(self):
        return [node['attrs'].get('id', '') for node in elements(self.root, 'section') if 'feature' in node['attrs'].get('class', '').split()]

    @property
    def chapter_ids(self):
        return [node['attrs'].get('id', '') for node in elements(self.root, 'section') if 'chapter' in node['attrs'].get('class', '').split()]


def parse_markup(document):
    parser = DocumentParser()
    parser.feed(document)
    parser.close()
    return parser


def elements(node, tag=None):
    for child in node['children']:
        if isinstance(child, dict):
            if tag is None or child['tag'] == tag:
                yield child
            yield from elements(child, tag)


def text(node):
    if isinstance(node, str):
        return node
    return ' '.join(text(child) for child in node['children'])


def visible(fragment):
    return norm(text(parse_markup(fragment).root))


def markup_errors(document, parser=None):
    return list((parser or parse_markup(document)).errors)


def self_containment_errors(document, parser=None):
    parser = parser or parse_markup(document)
    errors = []
    if parser.external:
        errors.append('external-capable HTML elements: ' + json.dumps(parser.external[:5]))
    for value in parser.hrefs:
        if not value.startswith('#'):
            errors.append('non-anchor href: ' + value)
    for value in parser.srcs:
        errors.append('src attribute: ' + value)
    if re.search(r'@import|url\s*\(', '\n'.join(parser.css), re.I):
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
        body = text[match.end():end].strip()
        if not body:
            raise ValueError(f'empty plain-text feature body at {match.group(1)}')
        bodies[int(match.group(1))] = body
    return bodies


def html_feature_body(document, index, name, parser=None):
    parser = parser or parse_markup(document)
    fid = f'feature-{index:03d}'
    matches = [node for node in elements(parser.root, 'section') if node['attrs'].get('id') == fid and 'feature' in node['attrs'].get('class', '').split()]
    if len(matches) != 1:
        raise ValueError(f'HTML feature section mismatch at {index}: {len(matches)}')
    children = matches[0]['children']
    meaningful = [pos for pos, child in enumerate(children) if not isinstance(child, str) or child.strip()]
    if not meaningful or children[meaningful[0]]['tag'] != 'h3':
        raise ValueError(f'HTML feature heading missing at {index}')
    heading_pos = meaningful[0]
    heading = norm(text(children[heading_pos]))
    expected = f'{index:03d} — {name}'
    if heading != expected:
        raise ValueError(f'HTML feature heading mismatch at {index}: {heading}')
    body = norm(' '.join(text(child) for child in children[heading_pos + 1:]))
    if not body:
        raise ValueError(f'empty HTML feature body at {index}')
    return body


def source_narrative_mismatches(generator, sections, html_document, plain_text):
    expected_html = generator.build_document(sections)
    expected_plain = generator.plain_document(sections)
    actual_parser = parse_markup(html_document)
    expected_parser = parse_markup(expected_html)
    expected_ids = sorted(sections)
    try:
        actual_plain = plain_feature_bodies(plain_text, expected_ids)
    except Exception as error:
        actual_plain = {}
        plain_error = str(error)
    else:
        plain_error = None
    try:
        expected_plain_bodies = plain_feature_bodies(expected_plain, expected_ids)
    except Exception as error:
        raise ValueError('generated plain source is invalid: ' + str(error)) from error
    mismatches = []
    if plain_error:
        mismatches.append({'artifact': 'plain text', 'error': plain_error})
    for index in expected_ids:
        name = sections[index][0]
        try:
            actual_html_body = html_feature_body(html_document, index, name, actual_parser)
            expected_html_body = html_feature_body(expected_html, index, name, expected_parser)
            if actual_html_body != expected_html_body:
                mismatches.append({
                    'artifact': 'HTML', 'index': index,
                    'actual': actual_html_body[:160], 'expected': expected_html_body[:160],
                })
        except Exception as error:
            mismatches.append({'artifact': 'HTML', 'index': index, 'error': str(error)})
        if plain_error:
            continue
        try:
            actual_body = actual_plain[index]
            expected_body = expected_plain_bodies[index]
            if norm(actual_body) != norm(expected_body):
                mismatches.append({
                    'artifact': 'plain text', 'index': index,
                    'actual': norm(actual_body)[:160], 'expected': norm(expected_body)[:160],
                })
        except Exception as error:
            mismatches.append({'artifact': 'plain text', 'index': index, 'error': str(error)})
    if not mismatches:
        for artifact, actual, expected in [('HTML', html_document, expected_html), ('plain text', plain_text, expected_plain)]:
            if actual == expected:
                continue
            offset = next((pos for pos, pair in enumerate(zip(actual, expected)) if pair[0] != pair[1]), min(len(actual), len(expected)))
            mismatches.append({
                'artifact': artifact, 'section': 'generated non-feature content', 'offset': offset,
                'actual': actual[offset:offset + 160], 'expected': expected[offset:offset + 160],
            })
    return mismatches


def reviewed_non_feature_mismatches(generator):
    payload = {
        'quick': generator.QUICK,
        'scope_heading': generator.SCOPE_HEADING,
        'scope_paragraphs': generator.SCOPE_PARAGRAPHS,
        'dependency_intro': generator.DEPENDENCY_INTRO,
        'dependencies': generator.DEPENDENCIES,
        'chapters': generator.CHAPTERS,
        'integration_chapters': generator.INTEGRATION_CHAPTERS,
    }
    label = 'quick-start/scope/dependencies/chapter-intro'
    actual = {label: hashlib.sha256(json.dumps(payload, ensure_ascii=False, sort_keys=True).encode()).hexdigest()}
    generator_source = Path(generator.__file__).read_text().replace(str(generator.ROOT), '<handoff-root>')
    actual['generator-template'] = hashlib.sha256(generator_source.encode()).hexdigest()
    mismatches = []
    for _, filename in generator.INTEGRATION_CHAPTERS:
        section = filename.removesuffix('.txt')
        try:
            actual[section] = digest(generator.INTEGRATION_DIR / filename)
        except Exception as error:
            mismatches.append({'section': section, 'error': str(error)})
    for section, expected in REVIEWED_NON_FEATURE_HASHES.items():
        if section in actual and actual[section] != expected:
            mismatches.append({'section': section, 'expected': expected, 'actual': actual[section]})
    return mismatches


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


def metric(value):
    if value is None:
        return 'n/a'
    if isinstance(value, (int, float)) and not isinstance(value, bool):
        return f'{value:,}'
    return str(value)


def unit_status_counts(rows):
    return {status: sum(row.get('status') == status for row in rows) for status in ['PASS', 'FAIL', 'ERROR', 'SKIP']}


def unit_counts_match(data, rows):
    counts = data.get('counts')
    expected = unit_status_counts(rows)
    return (
        type(data.get('testsRun')) is int and data.get('testsRun') == len(rows)
        and isinstance(counts, dict) and set(counts) == set(expected)
        and all(type(counts.get(status)) is int for status in expected) and counts == expected
    )


def unit_population(before, current):
    before_rows = before.get('tests', [])
    current_rows = current.get('tests', [])
    before_names = [row['name'] for row in before_rows]
    current_names = [row['name'] for row in current_rows]
    before_status = {row['name']: row['status'] for row in before_rows}
    current_status = {row['name']: row['status'] for row in current_rows}
    matching_names = [name for name in current_names if name in before_status]
    before_only_names = [name for name in before_names if name not in current_status]
    current_only_names = [name for name in current_names if name not in before_status]
    matching_rows = [row for row in before_rows if row['name'] in before_status and row['name'] in current_status]
    current_matching_rows = [row for row in current_rows if row['name'] in before_status]
    before_only_rows = [row for row in before_rows if row['name'] not in current_status]
    current_only_rows = [row for row in current_rows if row['name'] not in before_status]
    return {
        'matching': len(matching_names), 'before_only': len(before_only_names), 'current_only': len(current_only_names),
        'matching_names': matching_names, 'before_only_names': before_only_names, 'current_only_names': current_only_names,
        'before_counts': unit_status_counts(before_rows), 'current_counts': unit_status_counts(current_rows),
        'matching_before_counts': unit_status_counts(matching_rows), 'matching_current_counts': unit_status_counts(current_matching_rows),
        'before_only_counts': unit_status_counts(before_only_rows), 'current_only_counts': unit_status_counts(current_only_rows),
    }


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
    safe_metrics = {key: metric(value) for key, value in metrics.items()}
    body = json.dumps({'errors': errors, 'metrics': safe_metrics}, ensure_ascii=False)
    return '<!doctype html><html lang="en"><head><meta charset="utf-8"><style>body{font:14px Arial,sans-serif;margin:24px}pre{white-space:pre-wrap}</style></head><body><main><h1>FAIL</h1><p>Report finalization did not complete.</p><pre>' + esc(body) + '</pre></main></body></html>'


def write_report(path, document, errors, metrics, stage='report'):
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(document)
        return path, None
    except Exception as error:
        errors.append({'stage': stage, 'error': 'requested report write failed', 'details': type(error).__name__ + ': ' + str(error)})
        fallback = path.with_name(path.name + '.failure.html')
        try:
            fallback.parent.mkdir(parents=True, exist_ok=True)
            fallback.write_text(failure_report(errors, metrics))
            return fallback, error
        except Exception as fallback_error:
            errors.append({'stage': stage, 'error': 'failure report write failed', 'details': type(fallback_error).__name__ + ': ' + str(fallback_error)})
            return None, fallback_error


def finalize_log(path, run):
    rows = []
    if path.exists():
        rows = [json.loads(line) for line in path.read_text().splitlines() if line.strip()]
        if any(not isinstance(row, dict) for row in rows):
            raise ValueError('validation log entries must be JSON objects')
    rows = [row for row in rows if not (row.get('report_path') == run['report_path'] and row.get('attempt') == run['attempt'])]
    rows.append(run)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + '.tmp')
    try:
        temporary.write_text('\n'.join(json.dumps(row, ensure_ascii=False) for row in rows) + '\n')
        temporary.replace(path)
    except Exception:
        temporary.unlink(missing_ok=True)
        raise


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--repo', type=Path, required=True)
    parser.add_argument('--base', type=Path, required=True)
    parser.add_argument('--branch', required=True)
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('--merge-base', default=REVIEWED_MERGE_BASE)
    parser.add_argument('--unit-results', type=Path)
    parser.add_argument('--unit-results-before', type=Path)
    args = parser.parse_args()
    started = time.monotonic()
    v = Validation()
    results = {}
    base_metrics = {}
    final = args.base / 'final/documentation'
    index = final / 'index.html'
    plain = final / 'specification.txt'
    user_text = args.base / 'final/user-facing-documentation.txt'
    final_readme = final / 'README.md'
    repo_readme = args.repo / DOC_ROOT / 'README.md'
    repo_plain = args.repo / DOC_ROOT / 'specification.txt'
    log_path = args.base / 'work/hierarchical/validation-log.jsonl'
    report_path = args.report
    archive_root = args.base / 'work/archive/final-correction-rerun-pre'
    archive = archive_root / 'final/documentation/index.html'
    archive_plain = archive_root / 'final/documentation/specification.txt'
    archive_integrations = archive_root / 'work/hierarchical/integration'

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
        merge_base = git(args.repo, 'merge-base', head, args.merge_base)
        committed = git(args.repo, 'diff', '--name-only', args.merge_base, head).splitlines()
        uncommitted = git(args.repo, 'diff', '--name-only', args.merge_base).splitlines()
        untracked = git(args.repo, 'ls-files', '--others', '--exclude-standard').splitlines()
        changed = sorted(set(committed + uncommitted + untracked))
        outside = [path for path in changed if not path.startswith(DOC_ROOT)]
        if merge_base != args.merge_base:
            v.fail('repository_scope', 'reviewed merge-base is not an ancestor of HEAD', {'reviewed': args.merge_base, 'actual': merge_base})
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
        return {'branch': branch, 'head': head, 'remote': remote, 'merge_base': merge_base, 'status': status, 'changed': changed}

    results['repository_scope'] = v.stage('repository_scope', repository_scope)

    def html_structure():
        document = index.read_text()
        size = index.stat().st_size
        if not 1000000 <= size <= 1200000:
            v.fail('html_structure', 'HTML size outside 1–1.2 MB', size)
        coverage = results['source_coverage']
        if not coverage:
            v.fail('html_structure', 'source coverage unavailable')
            return None
        parser = parse_markup(document)
        expected_ids = [f'feature-{index:03d}' for index in coverage['expected']]
        actual_ids = parser.feature_ids
        if actual_ids != expected_ids:
            v.fail('html_structure', 'feature section coverage mismatch', {'actual': actual_ids, 'expected': expected_ids})
        ids = parser.ids
        duplicates = sorted({value for value in ids if ids.count(value) > 1})
        if duplicates:
            v.fail('html_structure', 'duplicate HTML ids', duplicates)
        broken = sorted({target[1:] for target in parser.hrefs if target.startswith('#') and target[1:] not in ids})
        if broken:
            v.fail('html_structure', 'broken internal anchors', broken)
        external = self_containment_errors(document, parser)
        if external:
            v.fail('html_structure', 'HTML is not self-contained', external)
        imbalance = markup_errors(document, parser)
        if imbalance:
            v.fail('html_structure', 'unbalanced HTML markup', imbalance)
        body_errors = []
        for feature_index in coverage['expected']:
            try:
                html_feature_body(document, feature_index, coverage['features'][feature_index]['name'], parser)
            except Exception as error:
                body_errors.append({'index': feature_index, 'error': str(error)})
        if body_errors:
            v.fail('html_structure', 'empty or inconsistent HTML feature body', body_errors)
        visible_text = norm(text(parser.root))
        required_text = ['100 kHz', 'not a measured benchmark', 'arithmetic estimates', 'Hermes Lite 2', 'Airspy', 'RTL-SDR', 'Brown Audio', 'microphone', 'transmit']
        missing = [value for value in required_text if value not in visible_text]
        if missing:
            v.fail('html_structure', 'required user capability or estimate label missing', missing)
        chapter_ids = [f'chapter-{indices[0]:03d}' for _, indices, _ in coverage['generator'].CHAPTERS]
        integration_ids = [filename.removesuffix('.txt') for _, filename in coverage['generator'].INTEGRATION_CHAPTERS]
        if len(chapter_ids) != 7 or any(target not in ids for target in chapter_ids + integration_ids):
            v.fail('html_structure', 'chapter or integration anchor missing')
        return {'document': document, 'parser': parser, 'size': size, 'sha256': digest(index), 'features': actual_ids, 'text': visible_text, 'ids': ids}

    results['html_structure'] = v.stage('html_structure', html_structure)

    def plain_text():
        artifact = results['html_structure']
        coverage = results['source_coverage']
        if not artifact or not coverage:
            v.fail('plain_text', 'HTML or source coverage unavailable')
            return None
        document = artifact['document']
        parser = artifact['parser']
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
                left = norm(html_feature_body(document, index, name, parser))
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

    def source_artifacts():
        coverage = results['source_coverage']
        artifact = results['html_structure']
        plain_result = results['plain_text']
        if not coverage or not artifact or not plain_result:
            v.fail('source_artifacts', 'source comparison inputs unavailable')
            return None
        generator = coverage['generator']
        sections = coverage['sections']
        document = artifact['document']
        text = plain.read_text()
        mismatches = source_narrative_mismatches(generator, sections, document, text)
        baseline_mismatches = reviewed_non_feature_mismatches(generator)
        items = baseline_mismatches + mismatches
        if baseline_mismatches:
            v.fail('source_artifacts', 'reviewed non-feature source changed', baseline_mismatches)
        if mismatches:
            v.fail('source_artifacts', 'final artifacts differ from generator source', mismatches[:8])
        samples = []
        if items:
            samples = [{
                'sample': item.get('section') or f"{item.get('artifact', 'artifact')} {item.get('index', '')}".strip(),
                'before': item.get('expected', item.get('error', 'n/a')),
                'after': item.get('actual', 'n/a'),
                'delta': 'mismatch',
            } for item in items[:4]]
        else:
            expected_html = generator.build_document(sections)
            expected_plain = generator.plain_document(sections)
            expected_parser = parse_markup(expected_html)
            actual_parser = artifact['parser']
            actual_plain_bodies = plain_feature_bodies(text, coverage['expected'])
            expected_plain_bodies = plain_feature_bodies(expected_plain, coverage['expected'])
            for feature_index in [0, 49, 50, 51]:
                name = coverage['features'][feature_index]['name']
                expected_body = html_feature_body(expected_html, feature_index, name, expected_parser)
                actual_body = html_feature_body(document, feature_index, name, actual_parser)
                samples.append({
                    'sample': f'Feature {feature_index:03d} rendered source → final HTML',
                    'before': expected_body[:220], 'after': actual_body[:220],
                    'delta': 'match' if expected_body == actual_body else 'mismatch',
                })
                expected_plain_body = norm(expected_plain_bodies[feature_index])
                actual_plain_body = norm(actual_plain_bodies[feature_index])
                samples.append({
                    'sample': f'Feature {feature_index:03d} plain source → final plain text',
                    'before': expected_plain_body[:220], 'after': actual_plain_body[:220],
                    'delta': 'match' if expected_plain_body == actual_plain_body else 'mismatch',
                })
            for section, expected in REVIEWED_NON_FEATURE_HASHES.items():
                samples.append({
                    'sample': f'Reviewed non-feature source {section}', 'before': expected, 'after': expected, 'delta': 'match',
                })
        return {'mismatches': len(items), 'samples': samples}

    results['source_artifacts'] = v.stage('source_artifacts', source_artifacts)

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
        artifact = results['html_structure']
        coverage = results['source_coverage']
        plain_result = results['plain_text']
        if not artifact or not coverage or not plain_result:
            v.fail('before_after', 'comparison inputs unavailable')
            return {}
        if not archive.exists():
            v.fail('before_after', 'archived comparison artifact missing', str(archive))
            return {}
        before_document = archive.read_text()
        before_parser = parse_markup(before_document)
        before_text = norm(text(before_parser.root))
        after_document = artifact['document']
        after_parser = artifact['parser']
        after_text = artifact['text']
        samples = []
        for label in ['file-basis occurrences', 'condition-source rows', 'hard-coded audio-rate divisor', 'full-band estimate disclaimer']:
            if label == 'file-basis occurrences':
                before = sum('data-file-basis' in node['attrs'] for node in elements(before_parser.root))
                after = sum('data-file-basis' in node['attrs'] for node in elements(after_parser.root))
            elif label == 'condition-source rows':
                before = sum('condition-source' in node['attrs'].get('class', '').split() for node in elements(before_parser.root, 'p'))
                after = sum('condition-source' in node['attrs'].get('class', '').split() for node in elements(after_parser.root, 'p'))
            else:
                phrase = 'hard-coded 48000' if label == 'hard-coded audio-rate divisor' else 'not a measured benchmark'
                before = before_text.count(phrase)
                after = after_text.count(phrase)
            samples.append({'sample': label, 'before': before, 'after': after, 'delta': delta(before, after)})
        archive_plain_text = archive_plain.read_text() if archive_plain.exists() else ''
        counts = {
            'before_html_bytes': archive.stat().st_size,
            'after_html_bytes': artifact['size'],
            'before_plain_bytes': archive_plain.stat().st_size if archive_plain.exists() else None,
            'after_plain_bytes': plain_result['bytes'],
            'before_first_pass_bytes': coverage['first_pass_bytes'],
            'after_source_bytes': coverage['deep_bytes'] + coverage['integration_bytes'],
            'before_features': len(before_parser.feature_ids),
            'after_features': len(artifact['features']),
            'before_chapters': len(re.findall(r'(?m)^CHAPTER \d{3} —', archive_plain_text)) if archive_plain_text else None,
            'after_chapters': plain_result['chapters'],
            'before_integrations': len(list(archive_integrations.glob('integration-*.txt'))) if archive_integrations.exists() else None,
            'after_integrations': plain_result['integrations'],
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
        base_metrics.update(metrics)
        artifact = results['html_structure'] or {}
        plain_result = results['plain_text'] or {}
        expected_metrics = {
            'html_bytes': artifact.get('size'),
            'html_sha256': artifact.get('sha256'),
            'plain_text_bytes': plain_result.get('bytes'),
            'feature_sections': 66,
            'input_catalog_entries': 67,
            'approved_scope_entries': 66,
            'chapters': 7,
            'integration_appendices': 4,
        }
        missing = [key for key in expected_metrics if key not in metrics or metrics[key] is None]
        if missing:
            v.fail('artifacts', 'generator metrics are unavailable', missing)
        mismatches = {
            key: {'actual': metrics.get(key), 'expected': expected}
            for key, expected in expected_metrics.items()
            if key in metrics and metrics[key] is not None and metrics[key] != expected
        }
        if mismatches:
            v.fail('artifacts', 'generator metrics do not match final artifacts', mismatches)
        v.artifacts.append({'path': str(metrics_path), 'bytes': metrics_path.stat().st_size, 'sha256': digest(metrics_path)})
        return {'files': len(v.artifacts)}

    results['artifacts'] = v.stage('artifacts', artifacts)

    def unit_tests():
        if not args.unit_results:
            return {'requested': False}
        data = json.loads(args.unit_results.read_text())
        if not isinstance(data, dict):
            v.fail('unit_tests', 'unit test results must be a JSON object')
            return None
        rows = data.get('tests')
        if not isinstance(rows, list) or not rows or any(not isinstance(row, dict) for row in rows):
            v.fail('unit_tests', 'unit test results must contain valid test rows')
            return None
        names = [row.get('name') for row in rows]
        if any(not isinstance(name, str) or not name for name in names) or len(set(names)) != len(names):
            v.fail('unit_tests', 'unit test names must be unique nonempty strings', names)
            return None
        invalid = [row for row in rows if row.get('status') not in {'PASS', 'SKIP'}]
        if data.get('status') != 'PASS' or data.get('errors') or invalid:
            v.fail('unit_tests', 'unit tests or directed fixtures did not pass', {'status': data.get('status'), 'errors': data.get('errors'), 'invalid': invalid})
        counts = data.get('counts')
        if not unit_counts_match(data, rows):
            v.fail('unit_tests', 'unit test summary does not match test rows', {
                'testsRun': data.get('testsRun'), 'expected_testsRun': len(rows),
                'counts': counts, 'expected_counts': unit_status_counts(rows),
            })
        before = None
        data['population'] = None
        if args.unit_results_before:
            before = json.loads(args.unit_results_before.read_text())
            before_rows = before.get('tests') if isinstance(before, dict) else None
            if not isinstance(before_rows, list) or not before_rows or any(not isinstance(row, dict) for row in before_rows):
                v.fail('unit_tests', 'unit test before results are invalid')
                before = None
            else:
                before_names = [row.get('name') for row in before_rows]
                invalid_before = [row for row in before_rows if row.get('status') not in {'PASS', 'FAIL', 'ERROR', 'SKIP'}]
                before_counts = unit_status_counts(before_rows)
                expected_before_status = 'FAIL' if before.get('errors') or before_counts['FAIL'] or before_counts['ERROR'] else 'PASS'
                if before.get('status') not in {'PASS', 'FAIL'} or invalid_before or any(not isinstance(name, str) or not name for name in before_names) or len(set(before_names)) != len(before_names):
                    v.fail('unit_tests', 'unit test before results are invalid', {'status': before.get('status'), 'invalid': invalid_before, 'names': before_names})
                    before = None
                elif before.get('status') != expected_before_status:
                    v.fail('unit_tests', 'unit test before status does not match test rows', {
                        'status': before.get('status'), 'expected': expected_before_status, 'counts': before_counts,
                    })
                    before = None
                elif not unit_counts_match(before, before_rows):
                    v.fail('unit_tests', 'unit test before summary does not match test rows', {
                        'testsRun': before.get('testsRun'), 'expected_testsRun': len(before_rows),
                        'counts': before.get('counts'), 'expected_counts': unit_status_counts(before_rows),
                    })
                    before = None
        if before:
            data['population'] = unit_population(before, data)
        data['before'] = before
        data['requested'] = True
        return data

    results['unit_tests'] = v.stage('unit_tests', unit_tests)

    previous_path = []
    if log_path.exists():
        try:
            rows = [json.loads(line) for line in log_path.read_text().splitlines() if line.strip()]
            if any(not isinstance(row, dict) for row in rows):
                raise ValueError('validation log entries must be JSON objects')
            previous_path = [row for row in rows if row.get('report_path') == str(args.report)]
        except Exception as error:
            v.fail('log', 'validation log could not be read', type(error).__name__ + ': ' + str(error))
    head = results['repository_scope']['head'] if results['repository_scope'] else ''
    branch = results['repository_scope']['branch'] if results['repository_scope'] else args.branch
    scope = results['repository_scope'] or {}
    previous = [row for row in previous_path if row.get('head') == head]
    cross_head_previous = [row for row in previous_path if row.get('head') != head]
    attempts = len(previous_path) + 1
    retries = len(previous)
    cross_head_attempts = len(cross_head_previous)
    coverage = results['source_coverage'] or {}
    artifact = results['html_structure'] or {}
    before = results['before_after'] or {}
    plain_result = results['plain_text'] or {}
    source_result = results['source_artifacts'] or {}
    unit: dict = results['unit_tests'] or {'requested': False}
    unit_before: dict = unit.get('before') or {}
    report_metrics = {
        'html_bytes': artifact.get('size'),
        'plain_text_bytes': plain_result.get('bytes'),
        'features': len(artifact['features']) if artifact.get('features') is not None else None,
        'base_html_bytes': base_metrics.get('html_bytes'),
        'base_plain_text_bytes': base_metrics.get('plain_text_bytes'),
    }
    report_result = {}

    def render_report(report_seconds: float | None = None, outer_wall: float = 0.0, current_wall: float | None = None):
        status = v.status
        wall = round(time.monotonic() - started, 6) if current_wall is None else current_wall
        report_duration = f'{report_seconds:.6f} s' if isinstance(report_seconds, (int, float)) else 'n/a'
        after_log_duration = next((item['duration_seconds'] for item in reversed(v.stages) if item['name'] == 'report_after_log'), None)
        counts = before.get('counts', {})
        features_after = len(artifact['features']) if artifact.get('features') is not None else None
        source_after = coverage.get('deep_bytes', 0) + coverage.get('integration_bytes', 0) if coverage and coverage.get('deep_bytes') is not None and coverage.get('integration_bytes') is not None else None
        catalog_after = len(coverage['expected']) if coverage.get('expected') is not None else None
        application_changes = len([path for path in scope.get('changed', []) if not path.startswith(DOC_ROOT)]) if scope else None
        unit_rows = unit.get('tests', []) if unit.get('requested') and isinstance(unit.get('tests'), list) else []
        unit_before_rows = unit_before.get('tests', []) if unit_before else []
        unit_before_count = len(unit_before_rows) if unit_before else None
        unit_after_count = len(unit_rows) if unit.get('requested') else None
        population = unit.get('population') or {}

        def count_row(label, count_in, count_out, assessment):
            return [label, metric(count_in), metric(count_out), delta(count_in, count_out), assessment]

        def status_summary(values):
            return ' / '.join(f'{values.get(status, 0)} {status}' for status in ['PASS', 'FAIL', 'ERROR', 'SKIP'])

        if population:
            unit_count_rows = [
                ['Unit test population (raw)', metric(unit_before_count), metric(unit_after_count), 'n/a', f"Raw delta {delta(unit_before_count, unit_after_count)} only; {population['matching']} matching, {population['before_only']} before-only, {population['current_only']} current-only; not clean regression coverage"],
                count_row('Matching test names', population['matching'], population['matching'], f"Before {status_summary(population['matching_before_counts'])} → current {status_summary(population['matching_current_counts'])}"),
                count_row('Before-only test names', population['before_only'], 0, f"Before {status_summary(population['before_only_counts'])}; absent from current"),
                count_row('Current-only test names', 0, population['current_only'], f"Current {status_summary(population['current_only_counts'])}; no before status"),
            ]
            unit_count_rows += [count_row(f'Unit test {status} status', population['before_counts'].get(status), population['current_counts'].get(status), 'Historical status counts; population churn means deltas are not clean coverage') for status in ['PASS', 'FAIL', 'ERROR', 'SKIP']]
        else:
            unit_count_rows = [count_row('Unit tests', unit_before_count, unit_after_count, 'Validated unit-result population; n/a when not supplied')]
        count_rows = [
            count_row('Catalog entries', len(coverage['features']) if coverage.get('features') is not None else None, catalog_after, '67 input rows → 66 approved + 1 excluded (WebSDR/KiwiSDR)'),
            count_row('Source narrative bytes', coverage.get('first_pass_bytes'), source_after, 'First-pass narratives → deep sources + four integration appendices'),
            count_row('Feature sections', counts.get('before_features'), features_after, '66 user features; CW remains one feature'),
            count_row('HTML bytes', counts.get('before_html_bytes'), artifact.get('size'), 'Self-contained hierarchical guide'),
            count_row('Plain-text bytes', counts.get('before_plain_bytes'), plain_result.get('bytes'), 'Markup-free conversion; unavailable values remain n/a'),
            count_row('Chapters', counts.get('before_chapters'), plain_result.get('chapters'), 'Seven chapters'),
            count_row('Integration appendices', counts.get('before_integrations'), plain_result.get('integrations'), 'Cross-feature signal chain, application, decoder, input/audio/TX'),
            count_row('Application source changes', None, application_changes, 'Committed + uncommitted + untracked scope; documentation-only expected'),
        ] + unit_count_rows
        sample_items = list(before.get('samples', [])) + list(source_result.get('samples', []))
        sample_rows = [[item.get('sample', 'n/a'), metric(item.get('before')), metric(item.get('after')), metric(item.get('delta'))] for item in sample_items]
        if not sample_rows:
            sample_rows = [['Source comparison samples', 'n/a', 'n/a', 'n/a']]
        stage_rows = [[item['name'], item['status'], f"{item['duration_seconds']:.6f} s" if isinstance(item.get('duration_seconds'), (int, float)) else 'n/a'] for item in v.stages]
        artifact_rows = [[item['path'], metric(item.get('bytes')), item.get('sha256', 'n/a')] for item in v.artifacts]
        base_metric_rows = [[key, metric(base_metrics.get(key))] for key in ['html_bytes', 'plain_text_bytes', 'feature_sections', 'input_catalog_entries', 'approved_scope_entries', 'chapters', 'integration_appendices']]
        prior_status = {row.get('name'): row.get('status') for row in unit_before_rows}
        current_by_name = {row.get('name'): row for row in unit_rows}
        before_only_names = set(population.get('before_only_names', []))
        ordered_rows = unit_rows + [row for row in unit_before_rows if row.get('name') in before_only_names]
        unit_result_rows = []
        for row in ordered_rows:
            name = row.get('name', 'n/a')
            current_row = current_by_name.get(name)
            duration = current_row.get('duration_seconds') if current_row else None
            unit_result_rows.append([
                name, prior_status.get(name, 'n/a'), current_row.get('status', 'n/a') if current_row else 'absent',
                f'{duration:.6f} s' if isinstance(duration, (int, float)) else 'n/a',
            ])
        if not unit_result_rows:
            unit_result_rows = [['Unit test results', 'n/a', 'n/a', 'n/a']]
        previous_failures = [{'attempt': item.get('attempt'), 'status': item.get('status'), 'errors': item.get('errors', [])} for item in previous if item.get('status') != 'PASS']
        command_args = ['python3', 'docs/functional-specification/validate_specification.py', '--repo', str(args.repo), '--base', str(args.base), '--branch', args.branch, '--report', str(args.report), '--merge-base', str(args.merge_base)]
        if args.unit_results:
            command_args += ['--unit-results', str(args.unit_results)]
        if args.unit_results_before:
            command_args += ['--unit-results-before', str(args.unit_results_before)]
        command = shlex.join(command_args)
        validator_path = args.repo / DOC_ROOT / 'validate_specification.py'
        test_path = args.repo / DOC_ROOT / 'test_validate_specification.py'
        observations = [
            ('Current errors', json.dumps(v.errors, ensure_ascii=False)),
            ('Previous failed runs', json.dumps(previous_failures, ensure_ascii=False)),
            ('Unit test population', json.dumps(population, ensure_ascii=False)),
            ('Attempts / retries', f'{attempts} total for report path; {retries} retries for current HEAD'),
            ('Cross-HEAD attempts', json.dumps([{'head': item.get('head'), 'attempt': item.get('attempt'), 'status': item.get('status')} for item in cross_head_previous], ensure_ascii=False)),
            ('Wall durations', f'Current wall={wall:.6f} s; outer through report={outer_wall:.6f} s; last report stage={report_duration}'),
            ('report_after_log timing', f'{after_log_duration:.6f} s' if isinstance(after_log_duration, (int, float)) else 'n/a'),
            ('Unit test wall', f"{unit['wall_seconds']:.6f} s" if isinstance(unit.get('wall_seconds'), (int, float)) else 'n/a'),
            ('Skips', 'Application build, deployment, runtime/end-to-end tests, database and live-environment checks: n/a for documentation-only work'),
            ('Tables affected', 'n/a — documentation-only'),
            ('Application source changes', metric(application_changes)),
            ('Report finalization', str(report_result.get('written') or 'pending') + (('; error=' + str(report_result.get('error'))) if report_result.get('error') else '')),
            ('Data quality', 'Static artifact, coverage, anchor, self-containment and plain-text checks only. Full-band CW figures are arithmetic planning estimates, not measured benchmarks. No runtime branch coverage is claimed.'),
        ]
        css = ':root{color-scheme:light}body{margin:0;background:#f8fafc;color:#172033;font:14px/1.45 Arial,Helvetica,sans-serif}main{max-width:1500px;margin:0 auto;padding:24px}h1,h2,h3{color:#075985}table{border-collapse:collapse;width:100%;margin:8px 0 16px}th,td{border:1px solid #cbd5e1;padding:6px;text-align:left;vertical-align:top}th{background:#e2e8f0}.pass{color:#166534;font-weight:bold}.fail{color:#b91c1c;font-weight:bold}td{overflow-wrap:anywhere}.meta{color:#475569}'
        out = ['<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>SDR++ Brown hierarchical guide validation report</title><style>' + css + '</style></head><body><main>']
        out.append('<h1>SDR++ Brown hierarchical guide validation report</h1><p class="meta">' + esc(status) + ' · validation wall ' + f'{wall:.6f}' + ' s · last report stage ' + report_duration + ' · attempts ' + str(attempts) + ' · retries ' + str(retries) + '</p>')
        metadata = [
            ('Repository', str(args.repo)), ('Branch', branch), ('HEAD', head or 'n/a'), ('Remote branch tip', scope.get('remote') or 'n/a'), ('Report', str(report_result.get('written') or args.report)),
            ('Final HTML', str(index)), ('Plain text', str(plain)), ('Generated UTC', datetime.now(timezone.utc).isoformat()),
            ('Command', command), ('Changed files', ', '.join(scope.get('changed', [])) if scope.get('changed') else 'n/a'),
            ('Validator SHA-256', digest(validator_path) if validator_path.exists() else 'n/a'), ('Test SHA-256', digest(test_path) if test_path.exists() else 'n/a'),
        ]
        out.append('<h2>Run metadata</h2>' + table(['Field', 'Value'], metadata))
        out.append('<h2>Headline counts</h2>' + table(['Measure', 'Count in / before', 'Count out / after', 'Delta', 'Assessment'], count_rows))
        out.append('<h2>Base generator metrics</h2>' + table(['Metric', 'Value'], base_metric_rows))
        out.append('<h2>Concrete before/after samples</h2>' + table(['Sample', 'Before', 'After', 'Delta'], sample_rows))
        out.append('<h2>Unit tests</h2>' + table(['Test', 'Before', 'After', 'Duration'], unit_result_rows))
        out.append('<h2>Validation stages</h2>' + table(['Stage', 'Status', 'Duration'], stage_rows))
        out.append('<h2>Artifacts and SHA-256</h2>' + table(['Path', 'Bytes', 'SHA-256'], artifact_rows))
        out.append('<h2>Errors, retries, skips and data quality</h2>' + table(['Observation', 'Value'], observations))
        out.append('</main></body></html>')
        return ''.join(out)

    def emit_report(name):
        def operation():
            try:
                report_durations = [item['duration_seconds'] for item in v.stages if item['name'].startswith('report')]
                elapsed = report_durations[-1] if report_durations else None
                wall = round(time.monotonic() - started, 6)
                document = render_report(report_seconds=elapsed, outer_wall=wall, current_wall=wall)
                problems = self_containment_errors(document) + markup_errors(document)
                if problems:
                    v.fail(name, 'report is not self-contained or balanced', problems)
                    document = failure_report(v.errors, report_metrics)
            except Exception as error:
                v.fail(name, 'report rendering failed', type(error).__name__ + ': ' + str(error))
                document = failure_report(v.errors, report_metrics)
            written, error = write_report(args.report, document, v.errors, report_metrics, stage=name)
            report_result.update({'written': str(written) if written else None, 'error': str(error) if error else None})
            return {'written': report_result['written'], 'error': report_result['error']}
        return v.stage(name, operation)

    def finalize():
        report_durations = [item['duration_seconds'] for item in v.stages if item['name'].startswith('report')]
        run = {
            'timestamp_utc': datetime.now(timezone.utc).isoformat(), 'status': v.status,
            'branch': branch, 'head': head, 'remote': scope.get('remote'), 'report_path': str(args.report),
            'written_report': report_result.get('written'), 'attempt': attempts, 'retries': retries, 'cross_head_attempts': cross_head_attempts,
            'wall_seconds': round(time.monotonic() - started, 6),
            'report_stage_seconds': report_durations[-1] if report_durations else None,
            'outer_wall_seconds': round(time.monotonic() - started, 6),
            'errors': v.errors, 'stages': v.stages,
        }
        try:
            finalize_log(log_path, run)
        except Exception as error:
            v.fail('log', 'validation log could not be finalized', type(error).__name__ + ': ' + str(error))
            return None
        return run

    emit_report('report')
    v.stage('log', finalize)
    logged_error_count = len(v.errors)
    emit_report('report_after_log')
    if report_result.get('error') is None:
        emit_report('report_final')
    if len(v.errors) != logged_error_count:
        before_log_final = len(v.errors)
        v.stage('log_final', finalize)
        if len(v.errors) != before_log_final:
            emit_report('report_log_failure')
    process_wall = round(time.monotonic() - started, 6)
    report_stage_seconds = next((item['duration_seconds'] for item in reversed(v.stages) if item['name'].startswith('report')), 'n/a')
    report_after_log_seconds = next((item['duration_seconds'] for item in reversed(v.stages) if item['name'] == 'report_after_log'), 'n/a')
    payload = {
        'status': v.status, 'report': report_result.get('written') or str(args.report), 'requested_report': str(args.report),
        'head': head, 'branch': branch, 'merge_base': scope.get('merge_base'), 'attempts': attempts, 'retries': retries, 'cross_head_attempts': cross_head_attempts,
        'validation_wall_seconds': process_wall, 'report_stage_seconds': report_stage_seconds, 'report_after_log_seconds': report_after_log_seconds, 'outer_wall_seconds': process_wall,
        'process_wall_seconds': process_wall, 'html_bytes': artifact.get('size'), 'plain_text_bytes': plain_result.get('bytes'),
        'features': len(artifact['features']) if artifact.get('features') is not None else 'n/a',
        'base_metrics': {key: metric(base_metrics.get(key)) for key in ['html_bytes', 'plain_text_bytes', 'feature_sections', 'input_catalog_entries', 'approved_scope_entries', 'chapters', 'integration_appendices']},
        'unit_tests': {'requested': bool(unit.get('requested')), 'testsRun': unit.get('testsRun', 'n/a'), 'counts': unit.get('counts', 'n/a'), 'wall_seconds': unit.get('wall_seconds', 'n/a'), 'population': unit.get('population')},
        'errors': v.errors, 'stages': v.stages, 'repository_scope': scope,
    }
    print(json.dumps(payload, ensure_ascii=False, indent=2))
    raise SystemExit(0 if not v.errors else 1)


if __name__ == '__main__':
    main()
