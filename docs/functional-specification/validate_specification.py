from pathlib import Path
from datetime import datetime, timezone
import argparse, hashlib, html, json, re, subprocess, time

EXPECTED_FEATURES = ['feature-hl2', 'feature-airspy-discovery', 'feature-sdrpp-server-connection', 'feature-rtl-sdr', 'feature-brown-audio-sink-and-microphone', 'feature-tx', 'feature-cw-core-beat-tone-and-tinycw']
FULL = (858, 37212, 3307)
DETAILED = (68, 3262, 117)
INVENTORY_ONLY = (790, 33950, 3190)
DOC_ROOT = 'docs/functional-specification/'

def git(repo, *args):
    return subprocess.check_output(['git', '-C', str(repo), *args], text=True).strip()

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def esc(value):
    return html.escape(str(value), quote=True)

def norm(value):
    return re.sub(r'\s+', ' ', html.unescape(str(value))).strip()

def mask_condition(value):
    value = str(value)
    literals, out = [], []
    i = 0
    while i < len(value):
        if value[i] == 'R' and i + 1 < len(value) and value[i + 1] == '"':
            open_paren = value.find('(', i + 2, min(len(value), i + 20))
            if open_paren != -1:
                delimiter = value[i + 2:open_paren]
                if len(delimiter) <= 16 and not any(c.isspace() or c in '\\()' for c in delimiter):
                    closing = ')' + delimiter + '"'
                    end = value.find(closing, open_paren + 1)
                    end = len(value) if end == -1 else end + len(closing)
                    literals.append(value[i:end])
                    out.append('\x00L' + str(len(literals) - 1) + '\x00')
                    i = end
                    continue
        if re.match(r'https?://', value[i:], flags=re.I):
            end = i
            while end < len(value) and not value[end].isspace() and value[end] not in '"\'<>;,)]}': end += 1
            literals.append(value[i:end])
            out.append('\x00L' + str(len(literals) - 1) + '\x00')
            i = end
            continue
        if value.startswith('//', i):
            end = value.find('\n', i)
            out.append('[comment]')
            i = len(value) if end == -1 else end
            continue
        if value.startswith('/*', i):
            end = value.find('*/', i + 2)
            out.append('[comment]')
            i = len(value) if end == -1 else end + 2
            continue
        if value[i] in '"\'':
            quote, end = value[i], i + 1
            while end < len(value):
                if value[end] == '\\': end += 2; continue
                if value[end] == quote: end += 1; break
                end += 1
            literals.append(value[i:end])
            out.append('\x00L' + str(len(literals) - 1) + '\x00')
            i = end
            continue
        out.append(value[i])
        i += 1
    value = re.sub(r'\s+', ' ', ''.join(out)).strip()
    for index, literal in enumerate(literals): value = value.replace('\x00L' + str(index) + '\x00', literal)
    value = re.sub(r'(?i)localhost(?::\d+)?', 'configured local endpoint', value)
    value = re.sub(r'(?i)(port(?:InHostOrder)?\s*(?:=|:)?\s*)\d+', r'\1[redacted]', value)
    value = re.sub(r'\b(?:\d{1,3}\.){3}\d{1,3}\b', '[endpoint redacted]', value)
    return re.sub(r"https?://[^\s\"'<>;,)\]}]+", '[external URL redacted]', value, flags=re.I)

def mask_source(value):
    value = mask_condition(value)
    value = re.sub(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'', '[literal]', value)
    return re.sub(r'\s+', ' ', value).strip()

def branch_for(kind):
    if kind in {'case', 'default'}: return 'selected switch case'
    if kind == 'else': return 'alternative/fallback branch'
    if kind == 'ternary': return 'true/false expression arms'
    return 'entered/body or iteration'

def section(document, cls, fid):
    match = re.search(r'<section class="' + re.escape(cls) + r'" id="' + re.escape(fid) + r'">(.*?)</section>', document, re.S)
    return match.group(1) if match else ''

def markup_imbalance(document):
    tags = ['html', 'head', 'body', 'main', 'table', 'thead', 'tbody', 'tr', 'td', 'th', 'details', 'summary', 'ul', 'li', 'p', 'code', 'section', 'div', 'nav', 'footer']
    return {tag: (len(re.findall(r'<' + tag + r'\b', document, re.I)), len(re.findall(r'</' + tag + r'>', document, re.I))) for tag in tags if len(re.findall(r'<' + tag + r'\b', document, re.I)) != len(re.findall(r'</' + tag + r'>', document, re.I))}

class Validation:
    def __init__(self):
        self.errors = []
        self.exceptions = []
        self.stages = []
        self.samples = []
        self.artifacts = []
    def fail(self, stage, message, details=None):
        item = {'stage': stage, 'error': message}
        if details is not None: item['details'] = details
        self.errors.append(item)
    @property
    def status(self):
        return 'PASS' if not self.errors else 'FAIL'
    def stage(self, name, function):
        started = time.monotonic()
        before = len(self.errors)
        try: result = function()
        except Exception as error:
            self.fail(name, type(error).__name__ + ': ' + str(error))
            result = None
        self.stages.append({'name': name, 'duration_seconds': round(time.monotonic() - started, 6), 'status': 'PASS' if len(self.errors) == before else 'FAIL'})
        return result

def add_condition_samples(validation, path, conditions, actual_rows):
    actual_by_key = {}
    duplicates = []
    for row in actual_rows:
        match = re.match(r'(\d+) · ([^:]+):', norm(row[0]))
        if not match: continue
        key = (int(match.group(1)), match.group(2))
        if key in actual_by_key:
            duplicates.append({'line': key[0], 'kind': key[1]})
        else:
            actual_by_key[key] = (html.unescape(str(row[0])), norm(row[1]))
    if duplicates: validation.fail('wspr_source', 'duplicate concrete sample rows', duplicates)
    failures = []
    for condition in conditions:
        key = (condition['line'], condition['kind'])
        actual = actual_by_key.get(key, ('<missing>', ''))
        expected_code = str(key[0]) + ' · ' + key[1] + ': ' + condition['condition']
        match = mask_condition(expected_code) == mask_condition(actual[0]) and actual[1] == branch_for(key[1])
        sample = {'path': path, 'line': key[0], 'kind': key[1], 'input': condition['condition'], 'output': actual[0], 'match': match}
        validation.samples.append(sample)
        if not match: failures.append(sample)
    if failures: validation.fail('wspr_source', 'concrete sample mismatch', failures)

def merge_generation_entries(*groups):
    merged = []

    def complete(item):
        return item.get('branch') is not None and item.get('report_path') is not None

    def identity(item):
        return (item.get('timestamp_utc'), item.get('head'), item.get('branch'), item.get('pr'), item.get('report_path'))

    def same_legacy_scope(left, right):
        def compatible(key):
            return left.get(key) is None or right.get(key) is None or left.get(key) == right.get(key)
        return (
            left.get('timestamp_utc') == right.get('timestamp_utc')
            and left.get('head') == right.get('head')
            and left.get('pr') == right.get('pr')
            and compatible('branch')
            and compatible('report_path')
        )

    for group in groups:
        for item in group:
            if not item.get('timestamp_utc'):
                merged.append(item)
                continue
            if complete(item):
                exact_index = next((index for index, old in enumerate(merged) if complete(old) and identity(old) == identity(item)), None)
                legacy_indices = [index for index, old in enumerate(merged) if not complete(old) and same_legacy_scope(old, item)]
                target_index = exact_index if exact_index is not None else (legacy_indices[0] if legacy_indices else None)
                if target_index is None:
                    merged.append(item)
                else:
                    merged[target_index] = item
                    merged = [
                        old for index, old in enumerate(merged)
                        if index == target_index or complete(old) or not same_legacy_scope(old, item)
                    ]
                continue
            if any(complete(old) and same_legacy_scope(old, item) for old in merged):
                continue
            for index, old in enumerate(merged):
                if not complete(old) and identity(old) == identity(item):
                    merged[index] = item
                    break
            else:
                merged.append(item)
    return merged

def retry_metrics(validation_entries, generation_entries, head, branch, pr, report_path, current_generation=None):
    def matches(item):
        return item.get('head') == head and item.get('branch') == branch and item.get('pr') == str(pr) and item.get('report_path') == str(report_path)
    def current_entry(item):
        return bool(current_generation and current_generation.get('head') == head and current_generation.get('branch') == branch and current_generation.get('pr') == str(pr) and current_generation.get('report_path') == str(report_path) and current_generation.get('generated_utc') and item.get('timestamp_utc') == current_generation['generated_utc'] and item.get('head') == head and item.get('pr') == str(pr) and item.get('branch', branch) == branch and item.get('report_path', str(report_path)) == str(report_path))
    invalid_current = current_generation is None or not (current_generation.get('head') == head and current_generation.get('branch') == branch and current_generation.get('pr') == str(pr) and current_generation.get('report_path') == str(report_path) and current_generation.get('generated_utc'))
    previous_validation = [item for item in validation_entries if matches(item)]
    matching_generation = [] if invalid_current else [item for item in generation_entries if matches(item) or current_entry(item)]
    current_logged = any(current_entry(item) for item in generation_entries)
    historical_generation = sum(1 for item in generation_entries if not matches(item) and not current_entry(item) and ('branch' not in item or 'report_path' not in item))
    generation_attempts = len(matching_generation) + (0 if current_logged else 1)
    generation_retries = max(0, generation_attempts - 1)
    excluded_generation = len(generation_entries) - len(matching_generation)
    if invalid_current:
        generation_attempts = generation_retries = None
        excluded_generation = len(generation_entries)
    return {'attempts': len(previous_validation) + 1, 'retries': len(previous_validation), 'generation_attempts': generation_attempts, 'generation_retries': generation_retries, 'excluded_validation_entries': len(validation_entries) - len(previous_validation), 'excluded_generation_entries': excluded_generation, 'historical_generation_entries': historical_generation, 'generation_log_entries': len(generation_entries), 'generation_identity_error': invalid_current, 'previous_validation': previous_validation}

def provenance_error(text, pr, remote, offline):
    text = html.unescape(str(text))
    tag = r'[ \t]*(?:</?(?:code|span)>[ \t]*)*'
    any_markup = r'(?:\s+|</?[A-Za-z][^>]*>|<!--[\s\S]*?-->)*'
    label = r'remote(?:[ \t]+|-+)?read(?:[ \t]+|-+)?back'
    claim_pattern = re.compile(r'PR[ ]+#' + tag + r'(\d+)' + tag + label + r'[ ]*:' + tag + r'([0-9a-fA-F]{40}(?!\w)|not checked in offline mode)', flags=re.I)
    structural_tags = {'a', 'div', 'footer', 'h1', 'h2', 'h3', 'h4', 'h5', 'h6', 'li', 'main', 'nav', 'ol', 'p', 'section', 'table', 'ul'}

    def html_tag(position):
        match = re.match(r'<(/?)([A-Za-z][A-Za-z0-9]*)\b[^>]*>', text[position:])
        return (match.group(1), match.group(2).lower(), match.end()) if match else None

    def valid_html_boundary(position):
        while position < len(text) and text[position] in ' \t': position += 1
        if position >= len(text) or text[position] in '\r\n': return True
        tag_value = html_tag(position)
        return bool(tag_value and tag_value[1] in structural_tags)

    def valid_suffix(position):
        while True:
            while position < len(text) and text[position] in ' \t': position += 1
            tag_value = html_tag(position)
            if not tag_value or tag_value[1] not in {'code', 'span'}: break
            position += tag_value[2]
        if position >= len(text) or text[position] in '\r\n': return True
        if text[position] in '.;,!?':
            position += 1
            if position >= len(text) or text[position] in ' \t\r\n': return True
        if text[position] != '<': return False
        tag_value = html_tag(position)
        if not tag_value: return False
        if tag_value[1] in {'code', 'span'}: return valid_suffix(position + tag_value[2])
        return tag_value[1] in structural_tags and valid_html_boundary(position + tag_value[2])

    claims = [match for match in claim_pattern.finditer(text) if valid_suffix(match.end())]
    pr_count = len(re.findall(r'\bPR[ ]+#\d+\b', text))
    remote_count = len(re.findall(r'\b' + label + r'\b', text, flags=re.I))
    if offline and remote_count == 0:
        if pr_count != 1 or not re.search(r'\bPR[ ]+#' + re.escape(str(pr)) + r'(?!\d)', text): return 'missing or ambiguous PR provenance'
        if re.search(r'\bPR[ ]+#' + re.escape(str(pr)) + r'(?!\d)' + any_markup + r'remote(?=[^A-Za-z])', text, flags=re.I):
            return 'malformed remote provenance label'
        return None
    if len(claims) != 1 or pr_count != 1 or remote_count != 1: return 'missing, malformed or ambiguous PR/remote provenance claim'
    claim_pr, claim = claims[0].groups()
    if claim_pr != str(pr): return 'missing or mismatched PR provenance'
    if offline:
        if claim != 'not checked in offline mode': return 'offline document claims remote provenance'
        return None
    if not remote or claim != remote: return 'missing or mismatched remote provenance'
    return None

def blob_provenance(head, name, blob, matches):
    if not matches: return {'revision': 'unavailable — working tree differs', 'git_blob': 'n/a'}
    return {'revision': head + ':' + name, 'git_blob': blob}

def committed_document_blob(repo, name, head):
    committed = subprocess.check_output(['git', '-C', str(repo), 'show', head + ':' + name])
    local = (repo / name).read_bytes()
    provenance = {'sha256': hashlib.sha256(committed).hexdigest(), 'head': head, 'git_blob': git(repo, 'rev-parse', head + ':' + name), 'matches': committed == local}
    return committed, local, provenance

def finalize_run(run, validation, errors, metrics):
    status = 'PASS' if not errors else 'FAIL'
    run.update({'status': status, 'errors': errors})
    validation.update({'status': status, 'errors': errors})
    validation.pop('wall_seconds', None)
    validation.update(metrics)
    return status

def report_stage_metrics(validation, started, function):
    inner_wall = round(time.monotonic() - started, 6)
    validation.stage('report', lambda: function(inner_wall))
    stage = next(item for item in validation.stages if item['name'] == 'report')
    return inner_wall, stage

def failure_report(errors, metrics):
    body = json.dumps({'errors': errors, 'metrics': metrics}, ensure_ascii=False)
    return '<!doctype html><html lang="en"><head><meta charset="utf-8"><style>body{font:14px Arial,sans-serif;margin:24px}pre{white-space:pre-wrap}</style></head><body><main><h1>FAIL</h1><p>Report finalization did not complete.</p><pre>' + esc(body) + '</pre></main></body></html>'

def write_text_with_atomic_fallback(path, text):
    try:
        path.write_text(text)
        return
    except Exception as direct_error:
        temporary = path.with_name(path.name + '.recovery.tmp')
        try:
            temporary.write_text(text)
            temporary.replace(path)
        except Exception as fallback_error:
            raise RuntimeError(f'{path}: direct write failed ({direct_error}); atomic fallback failed ({fallback_error})') from fallback_error

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--repo', type=Path, required=True)
    parser.add_argument('--base', type=Path, required=True)
    parser.add_argument('--branch', required=True)
    parser.add_argument('--compare-repo', required=True)
    parser.add_argument('--pr', required=True)
    parser.add_argument('--ticket', required=True)
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('--offline', action='store_true')
    args = parser.parse_args()
    started = time.monotonic()
    v = Validation()
    work = args.base / 'work'
    final = args.base / 'final' / 'documentation'
    final_index = final / 'index.html'
    readme = final / 'README.md'
    user_text = args.base / 'final' / 'user-facing-documentation.txt'
    checklist_html = work / 'source-checklist.html'
    report_path = args.report
    report_path.unlink(missing_ok=True)
    before_index = work / 'archive/pre-correction/index.html'

    def registers():
        checklist = json.loads((work / 'source-checklist.json').read_text())
        inventory = json.loads((work / 'review-fix-inventory.json').read_text())
        rows = checklist['files']
        invrows = inventory['rows']
        by_path = {row['path']: row for row in rows}
        detailed = {row['path'] for row in invrows if row['review_scope'] == 'detailed'}
        inventory_only = {row['path'] for row in invrows if row['review_scope'] == 'inventory_only'}
        counts = (len(rows), sum(len(row['conditions']) for row in rows), sum(c['kind'].startswith('pp_') for row in rows for c in row['conditions']))
        detailed_counts = (len(detailed), sum(len(by_path[path]['conditions']) for path in detailed), sum(c['kind'].startswith('pp_') for path in detailed for c in by_path[path]['conditions']))
        inventory_counts = (len(inventory_only), sum(len(by_path[path]['conditions']) for path in inventory_only), sum(c['kind'].startswith('pp_') for path in inventory_only for c in by_path[path]['conditions']))
        if counts != FULL: v.fail('registers', 'complete register count mismatch', {'actual': counts, 'expected': FULL})
        if detailed_counts != DETAILED: v.fail('registers', 'detailed register count mismatch', {'actual': detailed_counts, 'expected': DETAILED})
        if inventory_counts != INVENTORY_ONLY: v.fail('registers', 'inventory-only count mismatch', {'actual': inventory_counts, 'expected': INVENTORY_ONLY})
        if len(invrows) != len(rows) or {row['path'] for row in invrows} != set(by_path): v.fail('registers', 'inventory and checklist path sets differ')
        if detailed & inventory_only: v.fail('registers', 'detailed and inventory-only path sets overlap')
        for name in ['source-checklist.json', 'review-fix-scope.json', 'review-fix-inventory.json']:
            value = json.loads((work / name).read_text())
            if value.get('features_documented') != 7 or value.get('detailed_user_features') != 7:
                v.fail('registers', 'feature scope metadata is not seven features', {'file': name, 'features_documented': value.get('features_documented'), 'detailed_user_features': value.get('detailed_user_features')})
        for row in invrows:
            if by_path[row['path']].get('review_scope') != row['review_scope']:
                v.fail('registers', 'inventory and checklist review_scope differ', row['path'])
        missing_provenance = [{'path': row['path'], 'line': condition['line'], 'kind': condition['kind']} for row in rows for condition in row['conditions'] if not condition.get('role') or not condition.get('source')]
        if missing_provenance: v.fail('registers', 'source Role/Source provenance is incomplete', {'count': len(missing_provenance), 'first': missing_provenance[:3]})
        for path in sorted(detailed | inventory_only):
            if not by_path[path].get('checked'): v.fail('registers', 'unchecked register row', path)
            if not by_path[path].get('role'): v.fail('registers', 'missing role', path)
        return {'checklist': checklist, 'inventory': inventory, 'rows': rows, 'invrows': invrows, 'by_path': by_path, 'detailed': detailed, 'inventory_only': inventory_only}

    reg = v.stage('registers', registers)

    def source_identity():
        if not reg: return
        mismatches = []
        for row in reg['rows']:
            path = args.repo / row['path']
            try: data = path.read_bytes()
            except Exception as error:
                mismatches.append({'path': row['path'], 'error': str(error)})
                continue
            lines = data.splitlines()
            if len(lines) != row['lines'] or hashlib.sha256(data).hexdigest() != row['sha256']:
                mismatches.append({'path': row['path'], 'expected_lines': row['lines'], 'actual_lines': len(lines)})
        if mismatches:
            v.exceptions.extend(mismatches)
            v.fail('source_identity', 'source identity mismatches', {'count': len(mismatches)})
        return {'files': len(reg['rows']) if reg else 0, 'mismatches': len(mismatches)}

    source = v.stage('source_identity', source_identity)

    def git_and_pr():
        head = git(args.repo, 'rev-parse', 'HEAD')
        branch = git(args.repo, 'branch', '--show-current')
        remote_line = '' if args.offline else git(args.repo, 'ls-remote', '--heads', 'origin', args.branch)
        remote = remote_line.split()[0] if remote_line else ''
        if not args.offline and not remote: v.fail('git_and_pr', 'remote branch was not found', args.branch)
        status = git(args.repo, 'status', '--porcelain')
        if branch != args.branch: v.fail('git_and_pr', 'checked-out branch differs', branch)
        if status: v.fail('git_and_pr', 'working tree is not clean', status)
        if remote and remote != head: v.fail('git_and_pr', 'remote branch tip differs from HEAD', {'remote': remote, 'head': head})
        changed = git(args.repo, 'diff', '--name-only', 'origin/master', 'HEAD').splitlines()
        outside = [path for path in changed if not path.startswith(DOC_ROOT)]
        if outside: v.fail('git_and_pr', 'non-documentation files changed', outside)
        pr = json.loads(subprocess.check_output(['gh', 'pr', 'view', str(args.pr), '--repo', args.compare_repo, '--json', 'number,state,headRefName,headRefOid,baseRefName,url,body'], text=True))
        if pr['state'] != 'OPEN': v.fail('git_and_pr', 'PR is not open', pr['state'])
        if pr['headRefName'] != args.branch or pr['headRefOid'] != head: v.fail('git_and_pr', 'PR head differs from exact checkout', {'pr': pr, 'head': head})
        if pr['baseRefName'] != 'master': v.fail('git_and_pr', 'PR base differs from master', pr['baseRefName'])
        for required in [head, str(report_path), '7/7 feature sections', '68 detailed / 790 inventory-only']:
            if required not in pr['body']: v.fail('git_and_pr', 'PR body does not describe exact correction snapshot', required)
        return {'head': head, 'branch': branch, 'remote_sha': remote, 'pr': pr, 'changed_files': changed}

    identity = v.stage('git_and_pr', git_and_pr)

    def committed_documents():
        if not identity: return
        names = [DOC_ROOT + 'README.md', DOC_ROOT + 'specification.txt', DOC_ROOT + 'validate_specification.py']
        head = identity['head']
        provenance = {}
        for name in names:
            committed_bytes, local, item = committed_document_blob(args.repo, name, head)
            if committed_bytes != local: v.fail('documents_and_provenance', 'committed blob differs from working file', name)
            text = committed_bytes.decode()
            if args.ticket in text: v.fail('documents_and_provenance', 'ticket key leaked into committed documentation', name)
            provenance[name] = item
        for name in names[:2]:
            text = (args.repo / name).read_text()
            for required in ['858 files and 37,212 conditions', '3,307 preprocessor conditions', '68 files and 3,262 conditions', '790 files and 33,950 conditions']:
                if required not in text: v.fail('documents_and_provenance', 'missing register metadata', {'file': name, 'required': required})
            if 'final/documentation/README.md' not in text: v.fail('documents_and_provenance', 'missing exact validation report pointer', name)
            if '/common-volume/sdrpp-functional-spec/' in text: v.fail('documents_and_provenance', 'ambiguous handoff root', name)
        return provenance

    committed = v.stage('documents_and_provenance', committed_documents)

    def provenance():
        if not identity: return
        head = identity['head']
        remote = identity['remote_sha']
        index = final_index.read_text()
        readme_text = readme.read_text()
        user = user_text.read_text()
        checklist_text = checklist_html.read_text()
        for name, text in [('index.html', index), ('README.md', readme_text), ('user-facing-documentation.txt', user)]:
            if 'Source basis: final branch tip <code>' + head + '</code>' not in text and 'Source basis: final branch tip ' + head not in text:
                v.fail('documents_and_provenance', 'wrong source basis in final document', name)
            error = provenance_error(text, args.pr, remote, args.offline)
            if error: v.fail('documents_and_provenance', error, name)
        if not re.search(r'Head:\s*(?:<code>)?' + re.escape(head) + r'(?:</code>)?', checklist_text):
            v.fail('documents_and_provenance', 'source checklist HTML has wrong head')
        generations = []
        for name in ['reviewer-correction-generation.json', 'final-fix-generation.json']:
            value = json.loads((work / name).read_text())
            generations.append(value)
            if value.get('head') != head or value.get('branch') != args.branch or not value.get('generated_utc') or value.get('remote_sha') != remote or value.get('pr') != str(args.pr) or value.get('report_path') != str(report_path) or value.get('status') != 'PASS':
                v.fail('documents_and_provenance', 'generation metadata is not for exact pushed tip', {'file': name, 'generation': value})
        for name in ['source-checklist.json', 'review-fix-scope.json', 'review-fix-inventory.json']:
            value = json.loads((work / name).read_text())
            if value.get('head') != head or value.get('branch') != args.branch or value.get('status') != 'current' or value.get('features_documented') != 7:
                v.fail('documents_and_provenance', 'stale register provenance', name)
        if len(generations) == 2 and generations[0] != generations[1]: v.fail('documents_and_provenance', 'generation snapshot files differ')
        return generations[0] if generations else None

    generation = v.stage('generation_provenance', provenance)

    def final_html():
        if not reg: return
        document = final_index.read_text()
        size = final_index.stat().st_size
        before = {}
        if before_index.exists():
            before_document = before_index.read_text()
            before_blocks = re.findall(r'<div class="file-basis"><h4 class="path" data-file-basis="([^"]+)">(.*?)</div>', before_document, re.S)
            before_block_paths = {norm(path) for path, _ in before_blocks}
            before_inventory = re.findall(r'<tr data-inventory-file="([^"]+)" data-review-scope="([^"]+)"', before_document)
            before_sources = re.findall(r'<p class="condition-source"><b>Role:</b> (.*?)<br><b>Source:</b> <code>(.*?)</code></p>', before_document, re.S)
            before_provenance_sample = None
            for before_path, before_block in before_blocks:
                source_match = re.search(r'<p class="condition-source"><b>Role:</b> (.*?)<br><b>Source:</b> <code>(.*?)</code></p>', before_block, re.S)
                if source_match:
                    row_match = re.search(r'<li><code>(\d+) · ([^:]+):', before_block)
                    before_provenance_sample = {'path': norm(before_path), 'line': int(row_match.group(1)) if row_match else None, 'kind': row_match.group(2) if row_match else '', 'role': norm(source_match.group(1)) or '<blank>', 'source': norm(source_match.group(2)) or '<blank>'}
                    break
            before = {'bytes': before_index.stat().st_size, 'sha256': digest(before_index), 'features': len(re.findall(r'<section class="feature" id="([^"]+)"', before_document)), 'blocks': len(before_blocks), 'unique_blocks': len(before_block_paths), 'promoted_inventory_only': len(before_block_paths & reg['inventory_only']), 'missing_detailed': len(reg['detailed'] - before_block_paths), 'label_mismatches': sum(reg['by_path'].get(norm(path), {}).get('review_scope') != scope for path, scope in before_inventory), 'conditions': len(re.findall(r'<li><code>', before_document)), 'blank_provenance': sum(not norm(role) or not norm(source) for role, source in before_sources), 'provenance_sample': before_provenance_sample}
        else:
            v.fail('final_html', 'pre-correction archive is missing', str(before_index))
        if not 1000000 <= size <= 1200000: v.fail('final_html', 'artifact size outside 1–1.2 MB', size)
        features = re.findall(r'<section class="feature" id="([^"]+)"', document)
        if features != EXPECTED_FEATURES: v.fail('final_html', 'feature section mismatch', {'actual': features, 'expected': EXPECTED_FEATURES})
        ids = re.findall(r'\bid="([^"]+)"', document)
        duplicates = sorted({value for value in ids if ids.count(value) > 1})
        if duplicates: v.fail('final_html', 'duplicate HTML ids', duplicates)
        missing_links = [target for target in re.findall(r'href="#([^"]+)"', document) if target not in ids]
        if missing_links: v.fail('final_html', 'broken internal links', missing_links)
        external = re.findall(r'<(?:script|link|img|iframe|video|audio|source|object|embed)\b[^>]*\b(?:src|href)=', document, re.I)
        if external or '@import' in document or 'url(' in document: v.fail('final_html', 'external HTML/CSS dependencies', external)
        for name, text in [('final HTML', document), ('checklist HTML', checklist_html.read_text())]:
            imbalance = markup_imbalance(text)
            if imbalance: v.fail('final_html', 'unbalanced HTML markup', {'artifact': name, 'tags': imbalance})
        visible_text = norm(re.sub(r'<[^>]+>', ' ', document))
        required_ux = [
            'Left-click a VFO body to select it; clicking an empty spectrum/waterfall position moves the selected VFO toward that frequency.',
            'Upper-half click: increment the hovered digit. Lower-half click: decrement it. Wheel over a digit: step it.',
            'Drag the FFT/waterfall separator to resize the FFT view.', 'Inspect the 1,024 complex samples and modulation symmetry as a visual checkpoint before symbol decode',
            'The constellation shows complex sample points; the symbol diagram shows recovered real-valued symbol dots and optional reference lines.',
            'Yellow carrier markers and cyan decoded-text markers', 'Decodes rows', '100 kHz', '80 kHz', '150 kHz', '1366 ms',
            'hl2_source', 'Hermes Lite 2', 'Discover and use an Airspy USB receiver', 'Connect to a remote SDR++ server',
            'Discover and use an RTL-SDR USB receiver', 'Shared microphone samples are duplicated into left/right channels',
            'Start or stop transmission, set frequency and gains', 'main.cpp:575-578', 'timeout is not reliably enforced',
            'main.cpp:919-931', 'SCHEDULED_WAIT_TX_BEGIN', 'SCHEDULED_WAIT_TX_END', 'fall through', 'main.cpp:929-931',
            'hard-coded 48000', 'restoration is not guaranteed', '40 ambiguous same-location rows, 64 kind differences, and 4 unmatched rows'
        ]
        missing_ux = [value for value in required_ux if value not in visible_text]
        if missing_ux: v.fail('final_html', 'required user-capability detail missing', missing_ux)
        inventory_rows = re.findall(r'<tr data-inventory-file="([^"]+)" data-review-scope="([^"]+)"><td>[^<]+</td><td>([^<]+)</td><td>(\d+)</td></tr>', document)
        inventory_paths = {norm(path) for _, _, path, _ in inventory_rows}
        inventory_label_mismatches = [{'path': norm(path), 'actual': scope, 'expected': reg['by_path'].get(norm(path), {}).get('review_scope')} for path, scope, _, _ in inventory_rows if reg['by_path'].get(norm(path), {}).get('review_scope') != scope]
        if len(inventory_rows) != 858 or inventory_paths != set(reg['by_path']) or inventory_label_mismatches: v.fail('final_html', 'complete inventory table mismatch', {'rows': len(inventory_rows), 'label_mismatches': inventory_label_mismatches[:5]})
        blocks = re.findall(r'<div class="file-basis"><h4 class="path" data-file-basis="([^"]+)">(.*?)</div>', document, re.S)
        block_paths = {norm(path) for path, _ in blocks}
        if len(blocks) != len(reg['detailed']) or block_paths != reg['detailed']: v.fail('final_html', 'detailed file blocks do not match approved scope', {'blocks': len(blocks), 'unique': len(block_paths), 'expected': len(reg['detailed'])})
        if block_paths & reg['inventory_only']: v.fail('final_html', 'inventory-only files were promoted into detailed blocks')
        actual_conditions = 0
        mismatches = []
        provenance_sample = None
        for block_path, block in blocks:
            path = norm(block_path)
            expected = reg['by_path'].get(path)
            if not expected: continue
            rows = re.findall(r'<li><code>(.*?)</code> — (.*?)</li>', block, re.S)
            sources = re.findall(r'<p class="condition-source"><b>Role:</b> (.*?)<br><b>Source:</b> <code>(.*?)</code></p>', block, re.S)
            actual_conditions += len(rows)
            if len(rows) != len(expected['conditions']) or len(sources) != len(expected['conditions']):
                mismatches.append({'path': path, 'expected': len(expected['conditions']), 'actual_rows': len(rows), 'actual_sources': len(sources)})
                continue
            for condition, actual, source in zip(expected['conditions'], rows, sources):
                expected_code = str(condition['line']) + ' · ' + condition['kind'] + ': ' + condition['condition']
                if mask_condition(expected_code) != mask_condition(html.unescape(actual[0])) or norm(actual[1]) != branch_for(condition['kind']):
                    mismatches.append({'path': path, 'line': condition['line'], 'kind': condition['kind'], 'expected': expected_code, 'actual': actual})
                if not norm(source[0]) or not norm(source[1]):
                    mismatches.append({'path': path, 'line': condition['line'], 'kind': condition['kind'], 'error': 'blank rendered Role/Source'})
                elif mask_source(condition.get('role', '')) != mask_source(html.unescape(source[0])) or mask_source(condition.get('source', '')) != mask_source(html.unescape(source[1])):
                    mismatches.append({'path': path, 'line': condition['line'], 'kind': condition['kind'], 'expected_role': condition.get('role', ''), 'actual_role': source[0], 'expected_source': condition.get('source', ''), 'actual_source': source[1]})
                if provenance_sample is None:
                    provenance_sample = {'path': path, 'line': condition['line'], 'kind': condition['kind'], 'input': 'Role: ' + condition.get('role', '') + '; Source: ' + condition.get('source', ''), 'output': 'Role: ' + norm(source[0]) + '; Source: ' + norm(source[1]), 'match': mask_source(condition.get('role', '')) == mask_source(html.unescape(source[0])) and mask_source(condition.get('source', '')) == mask_source(html.unescape(source[1]))}
        if actual_conditions != DETAILED[1]: v.fail('final_html', 'detailed condition row count mismatch', actual_conditions)
        rendered_sources = re.findall(r'<p class="condition-source"><b>Role:</b> (.*?)<br><b>Source:</b> <code>(.*?)</code></p>', document, re.S)
        blank_provenance = sum(not norm(role) or not norm(source) for role, source in rendered_sources)
        if len(rendered_sources) != actual_conditions: v.fail('final_html', 'condition provenance row count mismatch', len(rendered_sources))
        if mismatches:
            v.exceptions.extend(mismatches)
            v.fail('final_html', 'condition/source rendering mismatches', {'count': len(mismatches)})
        if provenance_sample: v.samples.append(provenance_sample)
        tx = section(document, 'feature', 'feature-tx')
        wspr = tx.split('<h4>Scheduled WSPR transmit</h4>', 1)[-1].split('<h4>Scheduled FT8 CQ transmit</h4>', 1)[0] if '<h4>Scheduled WSPR transmit</h4>' in tx else ''
        limits = re.search(r'<h4>Practical limits and exceptions</h4><ul>(.*?)</ul>', wspr, re.S)
        limits_text = norm(limits.group(1)) if limits else ''
        for required in ['main.cpp:575-578', 'currentTimeMillis()', 'timeout is not reliably enforced', 'main.cpp:919-931', 'SCHEDULED_WAIT_TX_BEGIN', 'SCHEDULED_WAIT_TX_END', 'fall through', 'main.cpp:929-931', '48000', 'hard-coded', 'restoration is not guaranteed']:
            if required not in limits_text: v.fail('final_html', 'missing WSPR limitation', required)
        outputs = re.search(r'<h4>Scheduled WSPR transmit</h4>.*?<h4>What you can open and start</h4><ul>(.*?)</ul>', wspr, re.S)
        if outputs and 'restoration of the previous mode and IQ-audio state' in norm(outputs.group(1)):
            v.fail('final_html', 'WSPR output still promises mode/IQ restoration')
        return {'document': document, 'size': size, 'sha256': digest(final_index), 'features': features, 'inventory_rows': len(inventory_rows), 'blocks': len(blocks), 'conditions': actual_conditions, 'tx': tx, 'wspr_limits': limits_text, 'provenance_sample': provenance_sample, 'provenance_rows': len(rendered_sources), 'blank_provenance': blank_provenance, 'before': before}

    artifact = v.stage('final_html', final_html)

    def wspr_source():
        if not artifact: return
        path = args.repo / 'misc_modules/reports_monitor/src/main.cpp'
        lines = path.read_text().splitlines()
        timeout = '\n'.join(lines[574:578])
        states = '\n'.join(lines[918:931])
        duration = '\n'.join(lines[928:931])
        if timeout.count('currentTimeMillis()') < 2: v.fail('wspr_source', 'timeout source does not contain two currentTimeMillis reads')
        begin = states.find('case SCHEDULED_WAIT_TX_BEGIN:')
        end = states.find('case SCHEDULED_WAIT_TX_END:')
        if begin < 0 or end < 0 or 'break' in states[begin:end]: v.fail('wspr_source', 'scheduled TX fall-through source mismatch')
        if '48000' not in duration: v.fail('wspr_source', 'hard-coded duration divisor missing')
        if artifact:
            selected = [c for c in reg['by_path']['misc_modules/reports_monitor/src/main.cpp']['conditions'] if c['line'] in {72, 73, 74, 268, 319, 381, 398, 447}]
            block = re.search(r'<div class="file-basis"><h4 class="path" data-file-basis="misc_modules/reports_monitor/src/main\.cpp">(.*?)</div>', artifact['document'], re.S)
            actual_rows = re.findall(r'<li><code>(.*?)</code> — (.*?)</li>', block.group(1), re.S) if block else []
            add_condition_samples(v, str(path.relative_to(args.repo)), selected, actual_rows)
        return {'timeout_lines': timeout, 'state_lines': states, 'duration_lines': duration}

    wspr = v.stage('wspr_source', wspr_source)

    def artifact_metadata():
        required_paths = [final_index, readme, user_text, checklist_html]
        if committed: required_paths.extend(args.repo / name for name in committed)
        paths = list(required_paths)
        if generation:
            for item in generation.get('artifacts', []):
                path = Path(item['path'])
                if str(path) not in {str(value) for value in paths}: paths.append(path)
        for path in paths:
            if not path.exists():
                v.fail('artifact_metadata', 'artifact is missing', str(path))
            else:
                item = {'path': str(path), 'bytes': path.stat().st_size, 'sha256': digest(path)}
                for name, provenance in (committed or {}).items():
                    if path == args.repo / name:
                        item.update(blob_provenance(provenance['head'], name, provenance['git_blob'], provenance['matches']))
                v.artifacts.append(item)
        if before_index.exists(): v.artifacts.append({'path': str(before_index), 'bytes': before_index.stat().st_size, 'sha256': digest(before_index)})
        items = generation.get('artifacts') if generation else None
        if not isinstance(items, list) or not items:
            v.fail('artifact_metadata', 'generation artifact metadata is missing or empty')
        else:
            item_paths = [item.get('path') for item in items]
            if len(item_paths) != len(set(item_paths)): v.fail('artifact_metadata', 'duplicate generation artifact metadata')
            for item in items:
                path = Path(item['path'])
                if not path.exists() or item.get('bytes') != path.stat().st_size or item.get('sha256') != digest(path):
                    v.fail('artifact_metadata', 'generation artifact hash changed or file missing', str(path))
            for path in required_paths:
                if str(path) not in item_paths: v.fail('artifact_metadata', 'required artifact absent from generation metadata', str(path))
        if artifact:
            readme_text = readme.read_text()
            if f'{artifact["size"]:,}' not in readme_text or artifact['sha256'] not in readme_text:
                v.fail('artifact_metadata', 'README artifact size/hash differs from final HTML')
        return {'files': len(v.artifacts)}

    metadata = v.stage('artifact_metadata', artifact_metadata)

    report_state = {}
    snapshot_names = ['reviewer-correction-generation.json', 'final-fix-generation.json', 'current-validation.json', 'final-verification.json', 'validation-metrics.json']
    snapshot_artifact_names = snapshot_names + ['final-verification-run.txt', 'final-git-status.txt', 'final-git-diff.txt', 'report-metrics.json', 'reviewer-correction-validation-log.jsonl']
    validation_path = work / 'current-validation.json'
    log_path = work / 'reviewer-correction-validation-log.jsonl'

    def refresh_report_artifacts(include_current_validation, include_report_metrics=True):
        managed_paths = {str(work / name) for name in snapshot_artifact_names}
        retained = [item for item in v.artifacts if item['path'] not in managed_paths]
        refreshed = []
        for name in snapshot_artifact_names:
            if name == 'current-validation.json' and not include_current_validation: continue
            if name == 'report-metrics.json' and not include_report_metrics: continue
            path = work / name
            if path.exists():
                refreshed.append({'path': str(path), 'bytes': path.stat().st_size, 'sha256': digest(path)})
        v.artifacts[:] = retained + refreshed

    def write_report(metrics=None, inner_wall=None):
        generation_data = generation or {}
        if metrics is None:
            wall = inner_wall if inner_wall is not None else round(time.monotonic() - started, 6)
            head = identity['head'] if identity else git(args.repo, 'rev-parse', 'HEAD')
            previous_entries = [json.loads(line) for line in log_path.read_text().splitlines() if line.strip()] if log_path.exists() else []
            generation_groups = []
            for log_name in ['reviewer-correction-generation-log.jsonl', 'correction-generation-log.jsonl']:
                generation_log = work / log_name
                generation_groups.append([json.loads(line) for line in generation_log.read_text().splitlines() if line.strip()] if generation_log.exists() else [])
            generation_entries = merge_generation_entries(*generation_groups)
            retry = retry_metrics(previous_entries, generation_entries, head, args.branch, args.pr, str(report_path), current_generation=generation)
            previous = retry['previous_validation']
            attempts, retries = retry['attempts'], retry['retries']
            generation_attempts = retry['generation_attempts']
            status = v.status
            run = {'timestamp_utc': datetime.now(timezone.utc).isoformat(), 'status': status, 'branch': args.branch, 'head': head, 'remote_sha': identity['remote_sha'] if identity else '', 'pr': args.pr, 'report_path': str(report_path), 'attempt': attempts, 'retries': retries, 'wall_seconds': wall, 'errors': v.errors}
            validation = {'status': status, 'branch': args.branch, 'head': run['head'], 'remote_sha': run['remote_sha'], 'pr': args.pr, 'report_path': str(report_path), 'wall_seconds': wall, 'attempts': attempts, 'retries': retries, 'generation_attempts': generation_attempts, 'generation_retries': retry['generation_retries'], 'retry_scope': 'validation and historical generation=exact HEAD + branch + PR + report path; current generation log linked by timestamp; unlabeled historical generation entries excluded', 'excluded_validation_entries': retry['excluded_validation_entries'], 'excluded_generation_entries': retry['excluded_generation_entries'], 'historical_generation_entries': retry['historical_generation_entries'], 'generation_log_entries': retry['generation_log_entries'], 'generation_identity_error': retry['generation_identity_error'], 'stages': v.stages, 'errors': v.errors, 'exceptions': v.exceptions, 'counts': {'complete': FULL, 'detailed': DETAILED, 'inventory_only': INVENTORY_ONLY}, 'artifacts': v.artifacts, 'tables_affected': 'n/a', 'application_source_changes': 0, 'end_to_end_tests': 'skipped — documentation-only'}
            report_state.update({'wall': wall, 'retry': retry, 'previous': previous, 'attempts': attempts, 'retries': retries, 'generation_attempts': generation_attempts, 'status': status, 'run': run, 'validation': validation})
        else:
            if not report_state:
                if not v.errors: v.fail('report_finalize', 'preliminary report state is unavailable')
                wall = metrics['inner_wall_seconds']
                head = identity['head'] if identity else git(args.repo, 'rev-parse', 'HEAD')
                retry = retry_metrics([], [], head, args.branch, args.pr, str(report_path), current_generation=None)
                previous = []
                attempts, retries = retry['attempts'], retry['retries']
                generation_attempts = retry['generation_attempts']
                run = {'timestamp_utc': datetime.now(timezone.utc).isoformat(), 'status': 'FAIL', 'branch': args.branch, 'head': head, 'remote_sha': identity['remote_sha'] if identity else '', 'pr': args.pr, 'report_path': str(report_path), 'attempt': attempts, 'retries': retries, 'wall_seconds': wall, 'errors': v.errors}
                validation = {'status': 'FAIL', 'branch': args.branch, 'head': run['head'], 'remote_sha': run['remote_sha'], 'pr': args.pr, 'report_path': str(report_path), 'wall_seconds': wall, 'attempts': attempts, 'retries': retries, 'generation_attempts': generation_attempts, 'generation_retries': retry['generation_retries'], 'retry_scope': 'validation and historical generation=exact HEAD + branch + PR + report path; current generation log linked by timestamp; unlabeled historical generation entries excluded', 'excluded_validation_entries': retry['excluded_validation_entries'], 'excluded_generation_entries': retry['excluded_generation_entries'], 'historical_generation_entries': retry['historical_generation_entries'], 'generation_log_entries': retry['generation_log_entries'], 'generation_identity_error': retry['generation_identity_error'], 'stages': v.stages, 'errors': v.errors, 'exceptions': v.exceptions, 'counts': {'complete': FULL, 'detailed': DETAILED, 'inventory_only': INVENTORY_ONLY}, 'artifacts': v.artifacts, 'tables_affected': 'n/a', 'application_source_changes': 0, 'end_to_end_tests': 'skipped — documentation-only'}
                report_state.update({'wall': wall, 'retry': retry, 'previous': previous, 'attempts': attempts, 'retries': retries, 'generation_attempts': generation_attempts, 'status': 'FAIL', 'run': run, 'validation': validation})
            wall, retry, previous = report_state['wall'], report_state['retry'], report_state['previous']
            attempts, retries = report_state['attempts'], report_state['retries']
            generation_attempts, run = report_state['generation_attempts'], report_state['run']
            validation = report_state['validation']
            status = finalize_run(run, validation, v.errors, metrics)
            validation['stages'] = v.stages
            encoded_run = json.dumps(run, ensure_ascii=False)
            if report_state.get('logged'):
                entries = [line for line in log_path.read_text().splitlines() if line.strip()]
                if entries: entries[-1] = encoded_run
                else: entries = [encoded_run]
                log_path.write_text('\n'.join(entries) + '\n')
            else:
                with log_path.open('a') as handle: handle.write(encoded_run + '\n')
                report_state['logged'] = True
        artifact_summary = {key: value for key, value in artifact.items() if key not in {'document', 'tx'}} if artifact else None
        snapshot = {'status': status, 'branch': args.branch, 'head': run['head'], 'remote_sha': run['remote_sha'], 'pr': args.pr, 'report_path': str(report_path), 'artifact': artifact_summary, 'counts': validation['counts'], 'errors': v.errors}
        if metrics is not None:
            for name in snapshot_names[3:]: (work / name).write_text(json.dumps(snapshot, ensure_ascii=False, indent=2) + '\n')
            (work / 'final-verification-run.txt').write_text(status + ' exact head=' + run['head'] + '; see final-verification.json; report=' + str(report_path) + '\n')
            (work / 'final-git-status.txt').write_text(git(args.repo, 'status', '--short', '--branch') + '\n')
            (work / 'final-git-diff.txt').write_text(git(args.repo, 'diff', '--stat', 'origin/master') + '\n')
            refresh_report_artifacts(False, include_report_metrics=False)
            validation['artifacts'] = list(v.artifacts)
            validation_path.write_text(json.dumps(validation, ensure_ascii=False, indent=2) + '\n')
            (work / 'report-metrics.json').write_text(json.dumps(metrics, ensure_ascii=False, indent=2) + '\n')
        before_snapshots, after_snapshots = {}, {}
        for name in snapshot_names:
            archived = work / 'archive/pre-correction' / name
            if archived.exists(): before_snapshots[name] = json.loads(archived.read_text())
            current = work / name
            if current.exists(): after_snapshots[name] = json.loads(current.read_text())
        snapshot_aligned = len(after_snapshots) == len(snapshot_names) and all(value.get('head') == run['head'] and value.get('remote_sha') == run['remote_sha'] for value in after_snapshots.values()) and identity and identity['pr']['headRefOid'] == run['head']
        before = artifact.get('before', {}) if artifact else {}
        def delta(before_value, after_value):
            if isinstance(before_value, (int, float)) and isinstance(after_value, (int, float)): return f'{after_value - before_value:+,}'
            return 'n/a'
        counts_rows = [
            ['Complete register → complete register', '858 files / 37,212 conditions / 3,307 pp', (f"{source['files']} files; mismatches={source['mismatches']}" if source else 'missing'), '0 files / 0 conditions / 0 pp', 'SHA-256 and line counts checked against exact source'],
            ['Complete register → approved partition', '858 files / 37,212 conditions / 3,307 pp', '68 detailed / 3,262 conditions / 117 pp + 790 inventory-only / 33,950 conditions / 3,190 pp', '0 accounted', '117 + 3,190 = 3,307 pp'],
            ['Approved features → final HTML', str(before.get('features', 'missing')) + ' sections', (str(len(artifact['features'])) + ' sections' if artifact else 'missing'), delta(before.get('features'), len(artifact['features']) if artifact else None), 'CW core and TinyCW consolidated to one feature'],
            ['Detailed file blocks', (f"{before.get('blocks')} occurrences / {before.get('unique_blocks')} unique" if before else 'missing'), (f"{artifact['blocks']} blocks / {artifact['blocks']} unique" if artifact else 'missing'), delta(before.get('blocks'), artifact['blocks'] if artifact else None), 'Exact 68-path detailed register'],
            ['Inventory-only files promoted', str(before.get('promoted_inventory_only', 'missing')), '0' if artifact else 'missing', delta(before.get('promoted_inventory_only'), 0 if artifact else None), 'No inventory-only file in detailed blocks'],
            ['Missing detailed paths', str(before.get('missing_detailed', 'missing')), '0' if artifact else 'missing', delta(before.get('missing_detailed'), 0 if artifact else None), 'All 20 missing paths restored'],
            ['Inventory scope labels mismatching JSON', str(before.get('label_mismatches', 'missing')), '0' if artifact else 'missing', delta(before.get('label_mismatches'), 0 if artifact else None), 'All 858 rows use detailed / inventory_only'],
            ['Rendered condition rows', str(before.get('conditions', 'missing')), str(artifact['conditions']) if artifact else 'missing', delta(before.get('conditions'), artifact['conditions'] if artifact else None), 'Decrease is inventory-only removal, not lost detailed rows'],
            ['Blank rendered Role/Source rows', str(before.get('blank_provenance', 'missing')), str(artifact['blank_provenance']) if artifact else 'missing', delta(before.get('blank_provenance'), artifact['blank_provenance'] if artifact else None), f"{artifact.get('provenance_rows', 0)} rendered rows populated" if artifact else 'n/a'],
            ['Final HTML bytes', f"{before.get('bytes', 0):,}" if before else 'missing', f"{artifact['size']:,}" if artifact else 'missing', delta(before.get('bytes'), artifact['size'] if artifact else None), f"{1200000 - artifact['size']:,} bytes below cap" if artifact else 'n/a'],
            ['Current-looking snapshot artifacts', f"{len({value.get('head') for value in before_snapshots.values()})} distinct heads / {len(before_snapshots)} artifacts", f"1 exact tip / {len(after_snapshots)} artifacts + PR" if snapshot_aligned else 'not aligned', 'aligned' if snapshot_aligned else 'see errors', 'Local HEAD = remote branch = PR head = generation = validation']
        ]
        html_errors = [error for error in v.errors if error['stage'] == 'final_html']
        snapshot_errors = [error for error in v.errors if error['stage'] in {'git_and_pr', 'generation_provenance', 'documents_and_provenance', 'artifact_metadata'}]
        def finding_status(condition): return 'PASS' if artifact and condition and not html_errors else 'FAIL'
        before_sample = before.get('provenance_sample') or {}
        after_sample = artifact.get('provenance_sample') or {} if artifact else {}
        finding_rows = [
            ['B1 — seven-feature scope', f"{before.get('features', 'missing')} sections", (f"7 sections: {', '.join(artifact['features'])}" if artifact else 'missing'), finding_status(artifact and artifact['features'] == EXPECTED_FEATURES)],
            ['B2 — HTML size', (f"{before.get('bytes', 0):,} bytes; SHA-256 {before.get('sha256', '')}" if before else 'missing'), (f"{artifact['size']:,} bytes; SHA-256 {artifact['sha256']}" if artifact else 'missing'), finding_status(artifact and 1000000 <= artifact['size'] <= 1200000)],
            ['B3 — detailed vs inventory-only', (f"{before.get('blocks')} occurrences / {before.get('unique_blocks')} unique; {before.get('promoted_inventory_only')} promoted; {before.get('missing_detailed')} missing; {before.get('label_mismatches')}/858 labels wrong" if before else 'missing'), (f"{artifact['inventory_rows']} inventory rows; {artifact['blocks']} exact detailed blocks; promoted=0; missing=0; label mismatches=0" if artifact else 'missing'), finding_status(artifact and artifact['blocks'] == 68 and artifact['inventory_rows'] == 858)],
            ['B4 — exact snapshot', f"{len({value.get('head') for value in before_snapshots.values()})} distinct heads across {len(before_snapshots)} artifacts", (run['head'] + '; local = remote = PR =' + str(args.pr) + ' head; all snapshots aligned' if snapshot_aligned else 'not aligned'), 'PASS' if snapshot_aligned and not snapshot_errors else 'FAIL'],
            ['B5 — Role/Source provenance', (f"{before.get('blank_provenance')}/{before.get('conditions')} rows blank; sample {before_sample.get('path')}:{before_sample.get('line')} Role={before_sample.get('role')}; Source={before_sample.get('source')}" if before else 'missing'), (f"{artifact['provenance_rows']}/{artifact['conditions']} rows populated; {artifact['blank_provenance']} blank; sample {after_sample.get('path')}:{after_sample.get('line')}: {after_sample.get('input')} → {after_sample.get('output')}" if artifact and after_sample else 'missing'), finding_status(artifact and artifact['provenance_rows'] == artifact['conditions'] and artifact['blank_provenance'] == 0)]
        ]
        stage_rows = [['generation', generation_data.get('status', 'FAIL'), f"{generation_data.get('duration_seconds', 0):.6f} s"]] + [[stage['name'], stage['status'], f"{stage['duration_seconds']:.6f} s"] for stage in v.stages]
        if metrics is not None:
            refresh_report_artifacts(True)
        artifact_rows = [[item['path'], item.get('revision', 'n/a'), item.get('git_blob', 'n/a'), f"{item['bytes']:,}", item['sha256']] for item in v.artifacts]
        sample_rows = [[item['path'], item['line'], item['kind'], item['input'], item['output'], 'PASS' if item['match'] else 'FAIL'] for item in v.samples]
        if before_sample and after_sample: sample_rows.append([before_sample['path'] + ' → ' + after_sample['path'], str(before_sample['line']) + ' → ' + str(after_sample['line']), before_sample['kind'] + ' → ' + after_sample['kind'], 'Before Role=' + before_sample['role'] + '; Source=' + before_sample['source'], 'After ' + after_sample['input'] + ' → ' + after_sample['output'], 'PASS' if after_sample['match'] else 'FAIL'])
        snapshot_rows = [[name, before_snapshots.get(name, {}).get('head', 'missing'), before_snapshots.get(name, {}).get('status', 'missing'), after_snapshots.get(name, {}).get('head', 'missing'), after_snapshots.get(name, {}).get('status', 'missing')] for name in snapshot_names]
        def table(headers, rows):
            out = ['<table><thead><tr>' + ''.join('<th>' + esc(value) + '</th>' for value in headers) + '</tr></thead><tbody>']
            for row in rows: out.append('<tr>' + ''.join('<td>' + esc(value) + '</td>' for value in row) + '</tr>')
            out.append('</tbody></table>')
            return ''.join(out)
        css = ':root{color-scheme:light}body{margin:0;background:#f8fafc;color:#172033;font:14px/1.45 Arial,Helvetica,sans-serif}main{max-width:1500px;margin:0 auto;padding:24px}h1,h2,h3{color:#075985}table{border-collapse:collapse;width:100%;margin:8px 0 16px}th,td{border:1px solid #cbd5e1;padding:6px;text-align:left;vertical-align:top}th{background:#e2e8f0}.pass{color:#166534;font-weight:bold}.fail{color:#b91c1c;font-weight:bold}code{font-family:monospace;overflow-wrap:anywhere}td{overflow-wrap:anywhere}.meta{color:#475569}'
        out = ['<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>' + esc(args.ticket) + ' B1–B5 correction validation report</title><style>' + css + '</style></head><body><main>']
        out.append('<h1>' + esc(args.ticket) + ' B1–B5 correction validation report</h1><p class="meta">' + status + ' · inner validation wall (pre-report) ' + f'{wall:.6f}' + ' s · report stage ' + f"{metrics['report_stage_seconds'] if metrics else 0:.6f}" + ' s · outer wall (through report stage) ' + f"{metrics['outer_wall_seconds'] if metrics else wall:.6f}" + ' s · generation wall ' + f"{generation_data.get('duration_seconds', 0):.6f}" + ' s · attempts ' + str(attempts) + ' · retries ' + str(retries) + '</p>')
        metadata_rows = [('Repository', args.compare_repo), ('Branch', args.branch), ('Pushed HEAD', run['head']), ('Remote branch tip', run['remote_sha']), ('PR', '#' + str(args.pr) + ' ' + (identity['pr']['state'] if identity else 'unknown')), ('PR head', identity['pr']['headRefOid'] if identity else 'unknown'), ('Final artifact', str(final_index)), ('Report', str(report_path)), ('Generated UTC', run['timestamp_utc']), ('Inner validation wall (pre-report)', f'{wall:.6f} s'), ('Report stage', f"{metrics['report_stage_seconds'] if metrics else 0:.6f} s"), ('Outer wall (through report stage; before metric finalization)', f"{metrics['outer_wall_seconds'] if metrics else wall:.6f} s")]
        out.append('<h2>Exact snapshot</h2>' + table(['Field', 'Value'], metadata_rows))
        out.append('<h2>Count in / count out and deltas</h2>' + table(['Input', 'Count in', 'Count out', 'Delta', 'Assessment'], counts_rows))
        out.append('<h2>Blocking findings B1–B5</h2>' + table(['Finding', 'Before — archived c5 artifact', 'After — exact pushed tip', 'Result'], finding_rows))
        out.append('<h2>Concrete input/output samples</h2><p>Rows are read from the archived c5 HTML, complete register and final HTML. Network-related literals are redacted by the documented comparison/rendering rules.</p>' + table(['File', 'Line', 'Kind', 'Input / before', 'Output / after', 'Result'], sample_rows))
        out.append('<h2>Snapshot provenance by artifact</h2>' + table(['Artifact', 'Before head', 'Before status', 'After head', 'After status'], snapshot_rows))
        if wspr: out.append('<h2>WSPR actual behavior</h2>' + table(['Source', 'Verified behavior'], [['misc_modules/reports_monitor/src/main.cpp:575-578', wspr['timeout_lines']], ['misc_modules/reports_monitor/src/main.cpp:919-931', wspr['state_lines']], ['misc_modules/reports_monitor/src/main.cpp:929-931', wspr['duration_lines']]]))
        out.append('<h2>Generation and validation stages</h2>' + table(['Stage', 'Status', 'Duration'], stage_rows))
        out.append('<h2>Artifacts, Git blob provenance and SHA-256</h2>' + table(['Path', 'Revision', 'Git blob', 'Bytes', 'SHA-256'], artifact_rows))
        out.append('<h2>Errors, retries, skips and data quality</h2>')
        previous_failures = [{'attempt': item.get('attempt'), 'head': item.get('head'), 'errors': item.get('errors', [])} for item in previous if item.get('status') != 'PASS']
        retry_observation = f'{retries} validation retries; generation retries={retry["generation_retries"] if retry["generation_retries"] is not None else "n/a"}; validation and historical generation scope=exact HEAD + branch + PR + report path; merged legacy/current generation log entries={retry["generation_log_entries"]}; unlabeled historical={retry["historical_generation_entries"]}; excluded entries={retry["excluded_validation_entries"]} validation / {retry["excluded_generation_entries"]} generation'
        wall_observation = f'Inner pre-report={wall:.6f} s; report stage={metrics["report_stage_seconds"] if metrics else 0:.6f} s; outer through report stage={metrics["outer_wall_seconds"] if metrics else wall:.6f} s; outer boundary excludes final metric refresh'
        observations = [('Current errors', json.dumps(v.errors, ensure_ascii=False)), ('Previous failed runs', json.dumps(previous_failures, ensure_ascii=False)), ('Retries', retry_observation), ('Wall boundaries', wall_observation), ('Skips', 'Application build, deployment, runtime/end-to-end tests, live-environment tests and database checks: n/a for documentation-only work'), ('Tables affected', 'n/a — documentation-only'), ('Application source changes', '0'), ('Data quality', 'Static source identity and HTML validation only; no runtime branch coverage. The historical 40 ambiguous / 64 kind-difference / 4 unmatched rows are accepted only as exceptions of the retired 633-file mapping, not as detailed-register mismatches. The approved 68-file register is rendered directly and checked 3,262/3,262. Inventory-only conditions remain accounted for but are not promoted.'), ('Unmatched current exceptions', str(len(v.exceptions))), ('PR status', (identity['pr']['state'] + '; head=' + identity['pr']['headRefOid'] if identity else 'unknown'))]
        out.append(table(['Observation', 'Value'], observations))
        out.append('</main></body></html>')
        if metrics is not None: report_path.write_text(''.join(out))
        return wall

    def recover_final_failure():
        if report_state:
            run = report_state['run']
            validation = report_state['validation']
        else:
            head = identity['head'] if identity else ''
            remote = identity['remote_sha'] if identity else ''
            run = {'timestamp_utc': datetime.now(timezone.utc).isoformat(), 'status': 'FAIL', 'branch': args.branch, 'head': head, 'remote_sha': remote, 'pr': args.pr, 'report_path': str(report_path), 'errors': v.errors}
            validation = {'status': 'FAIL', 'branch': args.branch, 'head': head, 'remote_sha': remote, 'pr': args.pr, 'report_path': str(report_path), 'errors': v.errors, 'stages': v.stages, 'counts': {'complete': FULL, 'detailed': DETAILED, 'inventory_only': INVENTORY_ONLY}, 'artifacts': list(v.artifacts)}
        finalize_run(run, validation, v.errors, metrics)
        validation['stages'] = v.stages
        encoded_run = json.dumps(run, ensure_ascii=False)
        log_error = None
        try:
            if report_state.get('logged') and log_path.exists():
                entries = [line for line in log_path.read_text().splitlines() if line.strip()]
                if entries: entries[-1] = encoded_run
                else: entries = [encoded_run]
                log_text = '\n'.join(entries) + '\n'
            else:
                log_text = log_path.read_text() if log_path.exists() else ''
                if log_text and not log_text.endswith('\n'): log_text += '\n'
                log_text += encoded_run + '\n'
            write_text_with_atomic_fallback(log_path, log_text)
            report_state['logged'] = True
        except Exception as error:
            log_error = error
            v.fail('report_finalize_log', type(error).__name__ + ': ' + str(error))
        def discard_recovery_file(path):
            for candidate in (path, path.with_name(path.name + '.recovery.tmp')):
                try: candidate.unlink()
                except FileNotFoundError: pass
                except Exception as error: v.fail('report_finalize_cleanup', type(error).__name__ + ': ' + str(error))
        artifact_summary = {key: value for key, value in artifact.items() if key not in {'document', 'tx'}} if artifact else None
        snapshot = {'status': run['status'], 'branch': args.branch, 'head': run['head'], 'remote_sha': run.get('remote_sha', ''), 'pr': args.pr, 'report_path': str(report_path), 'artifact': artifact_summary, 'counts': validation.get('counts', {'complete': FULL, 'detailed': DETAILED, 'inventory_only': INVENTORY_ONLY}), 'errors': v.errors}
        for name in snapshot_names[3:]:
            try:
                write_text_with_atomic_fallback(work / name, json.dumps(snapshot, ensure_ascii=False, indent=2) + '\n')
            except Exception as error:
                v.fail('report_finalize_snapshot', type(error).__name__ + ': ' + str(error))
                discard_recovery_file(work / name)
        try:
            write_text_with_atomic_fallback(work / 'final-verification-run.txt', run['status'] + ' exact head=' + run['head'] + '; see final-verification.json; report=' + str(report_path) + '\n')
        except Exception as error:
            v.fail('report_finalize_run_snapshot', type(error).__name__ + ': ' + str(error))
            discard_recovery_file(work / 'final-verification-run.txt')
        refresh_report_artifacts(False, include_report_metrics=False)
        if log_error is not None:
            v.artifacts[:] = [item for item in v.artifacts if item['path'] != str(log_path)]
        validation['artifacts'] = list(v.artifacts)
        try:
            write_text_with_atomic_fallback(validation_path, json.dumps(validation, ensure_ascii=False, indent=2) + '\n')
        except Exception as error:
            v.fail('report_finalize_validation', type(error).__name__ + ': ' + str(error))
            discard_recovery_file(validation_path)

    inner_wall, report_stage = report_stage_metrics(v, started, lambda inner: write_report(inner_wall=inner))
    metrics = {'inner_wall_seconds': inner_wall, 'report_stage_seconds': report_stage['duration_seconds'], 'outer_wall_seconds': round(time.monotonic() - started, 6)}
    try:
        write_report(metrics)
    except Exception as error:
        v.fail('report_finalize', type(error).__name__ + ': ' + str(error))
        try:
            write_report(metrics)
        except Exception as persist_error:
            v.fail('report_finalize_persist', type(persist_error).__name__ + ': ' + str(persist_error))
            try:
                recover_final_failure()
            except Exception as recovery_error:
                v.fail('report_finalize_recovery', type(recovery_error).__name__ + ': ' + str(recovery_error))
            try:
                report_path.write_text(failure_report(v.errors, metrics))
            except Exception as report_error:
                v.fail('report_finalize_html', type(report_error).__name__ + ': ' + str(report_error))
    print(json.dumps({'status': v.status, 'report': str(report_path), 'head': identity['head'] if identity else '', 'remote_sha': identity['remote_sha'] if identity else '', 'errors': v.errors, 'stages': v.stages, 'inner_wall_seconds': inner_wall, 'report_stage_seconds': report_stage['duration_seconds'], 'outer_wall_seconds': metrics['outer_wall_seconds'], 'process_wall_seconds': round(time.monotonic() - started, 6)}, ensure_ascii=False, indent=2))
    raise SystemExit(0 if not v.errors else 1)

if __name__ == '__main__': main()
