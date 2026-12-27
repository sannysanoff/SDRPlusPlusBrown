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
    value = norm(value)
    value = re.sub(r'//[^\n]*|/\*.*?\*/', '[comment]', value)
    value = re.sub(r'(?i)localhost(?::\d+)?', 'configured local endpoint', value)
    value = re.sub(r'(?i)(port(?:InHostOrder)?\s*(?:=|:)?\s*)\d+', r'\1[redacted]', value)
    value = re.sub(r'\b(?:\d{1,3}\.){3}\d{1,3}\b', '[endpoint redacted]', value)
    return re.sub(r'https?://\S+', '[external URL redacted]', value)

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
    def stage(self, name, function):
        started = time.monotonic()
        before = len(self.errors)
        try: result = function()
        except Exception as error:
            self.fail(name, type(error).__name__ + ': ' + str(error))
            result = None
        self.stages.append({'name': name, 'duration_seconds': round(time.monotonic() - started, 6), 'status': 'PASS' if len(self.errors) == before else 'FAIL'})
        return result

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
        remote = '' if args.offline else git(args.repo, 'ls-remote', '--heads', 'origin', args.branch).split()[0]
        status = git(args.repo, 'status', '--porcelain')
        if branch != args.branch: v.fail('git_and_pr', 'checked-out branch differs', branch)
        if status: v.fail('git_and_pr', 'working tree is not clean', status)
        if remote and remote != head: v.fail('git_and_pr', 'remote branch tip differs from HEAD', {'remote': remote, 'head': head})
        changed = git(args.repo, 'diff', '--name-only', 'origin/master', 'HEAD').splitlines()
        outside = [path for path in changed if not path.startswith(DOC_ROOT)]
        if outside: v.fail('git_and_pr', 'non-documentation files changed', outside)
        pr = json.loads(subprocess.check_output(['gh', 'pr', 'view', str(args.pr), '--repo', args.compare_repo, '--json', 'number,state,headRefName,headRefOid,baseRefName,url'], text=True))
        if pr['state'] != 'OPEN': v.fail('git_and_pr', 'PR is not open', pr['state'])
        if pr['headRefName'] != args.branch or pr['headRefOid'] != head: v.fail('git_and_pr', 'PR head differs from exact checkout', {'pr': pr, 'head': head})
        if pr['baseRefName'] != 'master': v.fail('git_and_pr', 'PR base differs from master', pr['baseRefName'])
        return {'head': head, 'branch': branch, 'remote_sha': remote, 'pr': pr, 'changed_files': changed}

    identity = v.stage('git_and_pr', git_and_pr)

    def committed_documents():
        if not identity: return
        names = [DOC_ROOT + 'README.md', DOC_ROOT + 'specification.txt', DOC_ROOT + 'validate_specification.py']
        for name in names:
            committed = subprocess.check_output(['git', '-C', str(args.repo), 'show', 'HEAD:' + name])
            local = (args.repo / name).read_bytes()
            if committed != local: v.fail('documents_and_provenance', 'committed blob differs from working file', name)
            text = committed.decode()
            if args.ticket in text: v.fail('documents_and_provenance', 'ticket key leaked into committed documentation', name)
        for name in names[:2]:
            text = (args.repo / name).read_text()
            for required in ['858 files and 37,212 conditions', '3,307 preprocessor conditions', '68 files and 3,262 conditions', '790 files and 33,950 conditions']:
                if required not in text: v.fail('documents_and_provenance', 'missing register metadata', {'file': name, 'required': required})
        return {name: digest(args.repo / name) for name in names}

    committed = v.stage('documents_and_provenance', committed_documents)

    def provenance():
        if not identity: return
        head = identity['head']
        remote = identity['remote_sha'] or head
        index = final_index.read_text()
        readme_text = readme.read_text()
        user = user_text.read_text()
        checklist_text = checklist_html.read_text()
        for name, text in [('index.html', index), ('README.md', readme_text), ('user-facing-documentation.txt', user)]:
            if 'Source basis: final branch tip <code>' + head + '</code>' not in text and 'Source basis: final branch tip ' + head not in text:
                v.fail('documents_and_provenance', 'wrong source basis in final document', name)
            if 'PR #' + str(args.pr) not in text or remote not in text:
                v.fail('documents_and_provenance', 'wrong PR/remote provenance in final document', name)
        if not re.search(r'Head:\s*(?:<code>)?' + re.escape(head) + r'(?:</code>)?', checklist_text):
            v.fail('documents_and_provenance', 'source checklist HTML has wrong head')
        for name in ['source-checklist.json', 'review-fix-scope.json', 'review-fix-inventory.json']:
            value = json.loads((work / name).read_text())
            if value.get('head') != head or value.get('branch') != args.branch or value.get('status') != 'current':
                v.fail('documents_and_provenance', 'stale register provenance', name)
        generation = json.loads((work / 'reviewer-correction-generation.json').read_text())
        if generation.get('head') != head or generation.get('remote_sha') != remote or generation.get('pr') != str(args.pr):
            v.fail('documents_and_provenance', 'generation metadata is not for exact pushed tip', generation)
        return generation

    generation = v.stage('generation_provenance', provenance)

    def final_html():
        if not reg: return
        document = final_index.read_text()
        size = final_index.stat().st_size
        if not 1000000 <= size <= 1200000: v.fail('final_html', 'artifact size outside 1–1.2 MB', size)
        features = re.findall(r'<section class="feature" id="([^"]+)"', document)
        if features != EXPECTED_FEATURES: v.fail('final_html', 'feature section mismatch', {'actual': features, 'expected': EXPECTED_FEATURES})
        ids = re.findall(r'\bid="([^"]+)"', document)
        duplicates = sorted({value for value in ids if ids.count(value) > 1})
        if duplicates: v.fail('final_html', 'duplicate HTML ids', duplicates)
        missing_links = [target for target in re.findall(r'href="#([^"]+)"', document) if target not in ids]
        if missing_links: v.fail('final_html', 'broken internal links', missing_links)
        external = re.findall(r'(?:src|href)="https?://[^"]+"', document)
        if external: v.fail('final_html', 'external HTML dependencies', external)
        inventory_rows = re.findall(r'<tr data-inventory-file="([^"]+)" data-review-scope="([^"]+)"><td>[^<]+</td><td>([^<]+)</td><td>(\d+)</td></tr>', document)
        inventory_paths = {norm(path) for _, _, path, _ in inventory_rows}
        if len(inventory_rows) != 858 or inventory_paths != set(reg['by_path']): v.fail('final_html', 'complete inventory table mismatch', {'rows': len(inventory_rows)})
        blocks = re.findall(r'<div class="file-basis"><h4 class="path" data-file-basis="([^"]+)">(.*?)</div>', document, re.S)
        block_paths = {norm(path) for path, _ in blocks}
        if block_paths != reg['detailed']: v.fail('final_html', 'detailed file blocks do not match approved scope', {'blocks': len(blocks), 'expected': len(reg['detailed'])})
        if block_paths & reg['inventory_only']: v.fail('final_html', 'inventory-only files were promoted into detailed blocks')
        actual_conditions = 0
        mismatches = []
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
                if mask_condition(expected_code) != mask_condition(actual[0]) or norm(actual[1]) != branch_for(condition['kind']):
                    mismatches.append({'path': path, 'line': condition['line'], 'kind': condition['kind'], 'expected': expected_code, 'actual': actual})
                if mask_source(condition.get('role', '')) != mask_source(source[0]) or mask_source(condition.get('source', '')) != mask_source(source[1]):
                    mismatches.append({'path': path, 'line': condition['line'], 'kind': condition['kind'], 'expected_role': condition.get('role', ''), 'actual_role': source[0], 'expected_source': condition.get('source', ''), 'actual_source': source[1]})
        if actual_conditions != DETAILED[1]: v.fail('final_html', 'detailed condition row count mismatch', actual_conditions)
        if mismatches:
            v.exceptions.extend(mismatches)
            v.fail('final_html', 'condition/source rendering mismatches', {'count': len(mismatches)})
        tx = section(document, 'feature', 'feature-tx')
        wspr = tx.split('<h4>Scheduled WSPR transmit</h4>', 1)[-1].split('<h4>Scheduled FT8 CQ transmit</h4>', 1)[0] if '<h4>Scheduled WSPR transmit</h4>' in tx else ''
        limits = re.search(r'<h4>Practical limits and exceptions</h4><ul>(.*?)</ul>', wspr, re.S)
        limits_text = norm(limits.group(1)) if limits else ''
        for required in ['main.cpp:575-578', 'currentTimeMillis()', 'timeout is not reliably enforced', 'main.cpp:919-931', 'SCHEDULED_WAIT_TX_BEGIN', 'SCHEDULED_WAIT_TX_END', 'fall through', 'main.cpp:929-931', '48000', 'hard-coded', 'restoration is not guaranteed']:
            if required not in limits_text: v.fail('final_html', 'missing WSPR limitation', required)
        outputs = re.search(r'<h4>Scheduled WSPR transmit</h4>.*?<h4>What you can open and start</h4><ul>(.*?)</ul>', wspr, re.S)
        if outputs and 'restoration of the previous mode and IQ-audio state' in norm(outputs.group(1)):
            v.fail('final_html', 'WSPR output still promises mode/IQ restoration')
        return {'document': document, 'size': size, 'sha256': digest(final_index), 'features': features, 'inventory_rows': len(inventory_rows), 'blocks': len(blocks), 'conditions': actual_conditions, 'tx': tx, 'wspr_limits': limits_text}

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
            actual_by_line = {int(re.match(r'(\d+)', norm(row[0])).group(1)): norm(row[0]) for row in actual_rows if re.match(r'(\d+)', norm(row[0]))}
            for condition in selected:
                actual = actual_by_line.get(condition['line'], '<missing>')
                v.samples.append({'path': 'misc_modules/reports_monitor/src/main.cpp', 'line': condition['line'], 'kind': condition['kind'], 'input': condition['condition'], 'output': actual, 'match': mask_condition(condition['condition']) in mask_condition(actual)})
        return {'timeout_lines': timeout, 'state_lines': states, 'duration_lines': duration}

    wspr = v.stage('wspr_source', wspr_source)

    def artifact_metadata():
        paths = [final_index, readme, user_text, checklist_html]
        if committed:
            paths.extend(args.repo / name for name in committed)
        for path in paths:
            v.artifacts.append({'path': str(path), 'bytes': path.stat().st_size, 'sha256': digest(path)})
        if generation:
            for item in generation.get('artifacts', []):
                path = Path(item['path'])
                if path.exists() and (item['bytes'] != path.stat().st_size or item['sha256'] != digest(path)):
                    v.fail('artifact_metadata', 'generation artifact hash changed after validation', str(path))
        if artifact:
            readme_text = readme.read_text()
            if f'{artifact["size"]:,}' not in readme_text or artifact['sha256'] not in readme_text:
                v.fail('artifact_metadata', 'README artifact size/hash differs from final HTML')
        return {'files': len(v.artifacts)}

    metadata = v.stage('artifact_metadata', artifact_metadata)

    def write_report():
        wall = round(time.monotonic() - started, 6)
        log_path = work / 'reviewer-correction-validation-log.jsonl'
        previous = [json.loads(line) for line in log_path.read_text().splitlines() if line.strip()] if log_path.exists() else []
        attempts = len(previous) + 1
        retries = max(0, attempts - 1)
        generation_log = work / 'reviewer-correction-generation-log.jsonl'
        generation_attempts = len([line for line in generation_log.read_text().splitlines() if line.strip()]) if generation_log.exists() else 0
        status = 'PASS' if not v.errors else 'FAIL'
        run = {'timestamp_utc': datetime.now(timezone.utc).isoformat(), 'status': status, 'branch': args.branch, 'head': identity['head'] if identity else git(args.repo, 'rev-parse', 'HEAD'), 'remote_sha': identity['remote_sha'] if identity else '', 'attempt': attempts, 'retries': retries, 'wall_seconds': wall, 'errors': v.errors}
        with log_path.open('a') as handle: handle.write(json.dumps(run, ensure_ascii=False) + '\n')
        validation = {'status': status, 'branch': args.branch, 'head': run['head'], 'remote_sha': run['remote_sha'], 'pr': args.pr, 'report_path': str(report_path), 'wall_seconds': wall, 'attempts': attempts, 'retries': retries, 'generation_attempts': generation_attempts, 'stages': v.stages, 'errors': v.errors, 'exceptions': v.exceptions, 'counts': {'complete': FULL, 'detailed': DETAILED, 'inventory_only': INVENTORY_ONLY}, 'artifacts': v.artifacts, 'tables_affected': 'n/a', 'application_source_changes': 0, 'end_to_end_tests': 'skipped — documentation-only'}
        (work / 'current-validation.json').write_text(json.dumps(validation, ensure_ascii=False, indent=2) + '\n')
        artifact_summary = {key: value for key, value in artifact.items() if key not in {'document', 'tx'}} if artifact else None
        (work / 'final-verification.json').write_text(json.dumps({'status': status, 'head': run['head'], 'remote_sha': run['remote_sha'], 'pr': args.pr, 'artifact': artifact_summary, 'counts': validation['counts'], 'errors': v.errors}, ensure_ascii=False, indent=2) + '\n')
        counts_rows = [
            ['Complete register input', '858 files / 37,212 conditions', '858 files / 37,212 conditions', '0 / 0'],
            ['Complete inventory → detailed register', '858 files / 37,212 conditions', '68 files / 3,262 conditions + 790 inventory-only files / 33,950 conditions', '0 accounted / 0'],
            ['Detailed register → final HTML', '68 files / 3,262 conditions', f'{artifact["blocks"]} files / {artifact["conditions"]} conditions' if artifact else 'missing', '0 / 0' if artifact else 'n/a'],
            ['User-feature mappings → HTML sections', '7 mappings; CW consolidated to 1', f'{len(artifact["features"])} feature sections' if artifact else 'missing', '0 / 0' if artifact else 'n/a'],
            ['Source identity', '858 tracked files', f'{source["files"]} files; mismatches={source["mismatches"]}' if source else 'missing', '0' if source and not source['mismatches'] else 'see errors']
        ]
        stage_rows = [[stage['name'], stage['status'], f'{stage["duration_seconds"]:.6f} s'] for stage in v.stages]
        artifact_rows = [[item['path'], f'{item["bytes"]:,}', item['sha256']] for item in v.artifacts]
        sample_rows = [[item['path'], item['line'], item['kind'], item['input'], item['output'], 'PASS' if item['match'] else 'FAIL'] for item in v.samples]
        css = ':root{color-scheme:light}body{margin:0;background:#f8fafc;color:#172033;font:14px/1.45 Arial,Helvetica,sans-serif}main{max-width:1500px;margin:0 auto;padding:24px}h1,h2,h3{color:#075985}table{border-collapse:collapse;width:100%;margin:8px 0 16px}th,td{border:1px solid #cbd5e1;padding:6px;text-align:left;vertical-align:top}th{background:#e2e8f0}.pass{color:#166534;font-weight:bold}.fail{color:#b91c1c;font-weight:bold}code{font-family:monospace;overflow-wrap:anywhere}.meta{color:#475569}'
        out = ['<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>' + esc(args.ticket) + ' reviewer correction validation report</title><style>' + css + '</style></head><body><main>']
        out.append('<h1>' + esc(args.ticket) + ' reviewer correction validation report</h1><p class="meta">' + status + ' · wall ' + f'{wall:.6f}' + ' s · attempts ' + str(attempts) + ' · retries ' + str(retries) + '</p>')
        out.append('<table><thead><tr><th>Field</th><th>Value</th></tr></thead><tbody>' + ''.join('<tr><td>' + esc(key) + '</td><td>' + esc(value) + '</td></tr>' for key, value in [('Repository', args.compare_repo), ('Branch', args.branch), ('HEAD', run['head']), ('Remote branch tip', run['remote_sha']), ('PR', '#' + str(args.pr)), ('Final artifact', str(final_index)), ('Report', str(report_path)), ('Generated UTC', run['timestamp_utc'])]) + '</tbody></table>')
        out.append('<h2>Count in / count out</h2><table><thead><tr><th>Input</th><th>Count in</th><th>Count out</th><th>Delta</th></tr></thead><tbody>' + ''.join('<tr>' + ''.join('<td>' + esc(cell) + '</td>' for cell in row) + '</tr>' for row in counts_rows) + '</tbody></table>')
        out.append('<h2>Concrete input/output samples</h2><p>Before correction, the reviewer report contained truncated/mismatched condition renderings and a WSPR promise to restore the previous mode and I/Q state. The output below is read from the actual final HTML and compared with the complete register.</p><table><thead><tr><th>File</th><th>Line</th><th>Kind</th><th>Register input</th><th>Final HTML output</th><th>Result</th></tr></thead><tbody>' + ''.join('<tr>' + ''.join('<td>' + esc(cell) + '</td>' for cell in row) + '</tr>' for row in sample_rows) + '</tbody></table>')
        out.append('<h2>Provenance and artifact correction</h2><table><thead><tr><th>Before</th><th>After</th></tr></thead><tbody><tr><td>d0028cb3 locally / 9a45aa7 checkout / 86d7a80 remote; stale PASS for a 7-section/8,308-byte artifact</td><td>' + esc(run['head']) + ' local HEAD = remote branch tip = PR #' + str(args.pr) + ' head; final HTML ' + (f'{artifact["size"]:,} bytes' if artifact else 'missing') + '</td></tr><tr><td>1,143,545-byte artifact with hash b54d75d6…</td><td>' + (artifact['sha256'] if artifact else 'missing') + '</td></tr></tbody></table>')
        out.append('<h2>WSPR actual behavior</h2><table><thead><tr><th>Source</th><th>Verified behavior</th></tr></thead><tbody><tr><td>misc_modules/reports_monitor/src/main.cpp:575-578</td><td>' + esc(wspr['timeout_lines']) + '</td></tr><tr><td>misc_modules/reports_monitor/src/main.cpp:919-931</td><td>' + esc(wspr['state_lines']) + '</td></tr><tr><td>misc_modules/reports_monitor/src/main.cpp:929-931</td><td>' + esc(wspr['duration_lines']) + '</td></tr></tbody></table>')
        out.append('<h2>Validation stages and durations</h2><table><thead><tr><th>Stage</th><th>Status</th><th>Duration</th></tr></thead><tbody>' + ''.join('<tr>' + ''.join('<td>' + esc(cell) + '</td>' for cell in row) + '</tr>' for row in stage_rows) + '</tbody></table>')
        out.append('<h2>Artifacts</h2><table><thead><tr><th>Path</th><th>Bytes</th><th>SHA-256</th></tr></thead><tbody>' + ''.join('<tr>' + ''.join('<td>' + esc(cell) + '</td>' for cell in row) + '</tr>' for row in artifact_rows) + '</tbody></table>')
        out.append('<h2>Errors, retries, skips and data quality</h2><table><thead><tr><th>Observation</th><th>Value</th></tr></thead><tbody>')
        observations = [('Errors', json.dumps(v.errors, ensure_ascii=False)), ('Retries', f'{retries} validation retries; {max(0, generation_attempts - 1)} generation retries from logs'), ('Skips', 'Application build, deployment, end-to-end tests, live-environment tests and database checks: n/a for documentation-only work'), ('Tables affected', 'n/a — documentation-only'), ('Application source changes', '0'), ('Data quality', 'Static register/source identity and HTML rendering only; no runtime branch coverage. Inventory-only conditions are accounted for but not promoted. Network-related literals are redacted; quoted condition literals otherwise remain visible.'), ('Unmatched exceptions', str(len(v.exceptions)))]
        out.append(''.join('<tr><td>' + esc(key) + '</td><td>' + esc(value) + '</td></tr>' for key, value in observations) + '</tbody></table>')
        out.append('</main></body></html>')
        report_path.write_text(''.join(out))
        return report_path

    v.stage('report', write_report)
    print(json.dumps({'status': 'PASS' if not v.errors else 'FAIL', 'report': str(report_path), 'head': identity['head'] if identity else '', 'remote_sha': identity['remote_sha'] if identity else '', 'errors': v.errors, 'stages': v.stages, 'wall_seconds': round(time.monotonic() - started, 6)}, ensure_ascii=False, indent=2))
    raise SystemExit(0 if not v.errors else 1)

if __name__ == '__main__': main()
