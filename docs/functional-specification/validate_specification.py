from pathlib import Path
import argparse, hashlib, json, re, subprocess, sys

DOC_ROOT = 'docs/functional-specification/'

def git(repo, *args):
    return subprocess.check_output(['git', '-C', str(repo), *args], text=True).strip()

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
    errors = []
    head = git(args.repo, 'rev-parse', 'HEAD')
    branch = git(args.repo, 'branch', '--show-current')
    status = git(args.repo, 'status', '--porcelain')
    remote = '' if args.offline else git(args.repo, 'ls-remote', '--heads', 'origin', args.branch).split()[0]
    if branch != args.branch: errors.append({'stage': 'git_and_pr', 'error': 'checked-out branch differs', 'details': branch})
    if status: errors.append({'stage': 'git_and_pr', 'error': 'working tree is not clean', 'details': status})
    if remote and remote != head: errors.append({'stage': 'git_and_pr', 'error': 'remote branch tip differs from HEAD', 'details': {'remote': remote, 'head': head}})
    changed = git(args.repo, 'diff', '--name-only', 'origin/master', 'HEAD').splitlines()
    outside = [path for path in changed if not path.startswith(DOC_ROOT)]
    if outside: errors.append({'stage': 'git_and_pr', 'error': 'non-documentation files changed', 'details': outside})
    pr = json.loads(subprocess.check_output(['gh', 'pr', 'view', str(args.pr), '--repo', args.compare_repo, '--json', 'number,state,headRefName,headRefOid,baseRefName,url'], text=True))
    if pr['state'] != 'OPEN': errors.append({'stage': 'git_and_pr', 'error': 'PR is not open', 'details': pr['state']})
    if pr['headRefName'] != args.branch or pr['headRefOid'] != head:
        errors.append({'stage': 'git_and_pr', 'error': 'PR head differs from exact checkout', 'details': {'pr': pr, 'head': head}})
    if pr['baseRefName'] != 'master': errors.append({'stage': 'git_and_pr', 'error': 'PR base differs from master', 'details': pr['baseRefName']})
    names = [DOC_ROOT + 'README.md', DOC_ROOT + 'specification.txt', DOC_ROOT + 'validate_specification.py']
    for name in names:
        committed = subprocess.check_output(['git', '-C', str(args.repo), 'show', 'HEAD:' + name])
        if committed != (args.repo / name).read_bytes():
            errors.append({'stage': 'documents_and_provenance', 'error': 'committed blob differs from working file', 'details': name})
        if args.ticket in committed.decode(): errors.append({'stage': 'documents_and_provenance', 'error': 'ticket key leaked into committed documentation', 'details': name})
    expected_remote = remote or head
    generation_path = args.base / 'work/final-fix-generation.json'
    if not generation_path.exists():
        errors.append({'stage': 'generation_provenance', 'error': 'missing final generation metadata'})
    else:
        generation = json.loads(generation_path.read_text())
        if generation.get('head') != head or generation.get('remote_sha') != expected_remote or generation.get('pr') != str(args.pr):
            errors.append({'stage': 'generation_provenance', 'error': 'generation metadata is not for exact pushed tip', 'details': generation})
        for item in generation.get('artifacts', []):
            path = Path(item['path'])
            if not path.exists() or item['bytes'] != path.stat().st_size or item['sha256'] != hashlib.sha256(path.read_bytes()).hexdigest():
                errors.append({'stage': 'artifact_metadata', 'error': 'artifact hash changed after generation', 'details': str(path)})
    for name in ['source-checklist.json', 'review-fix-scope.json', 'review-fix-inventory.json']:
        value = json.loads((args.base / 'work' / name).read_text())
        if value.get('head') != head or value.get('branch') != args.branch or value.get('status') != 'current':
            errors.append({'stage': 'generation_provenance', 'error': 'stale register provenance', 'details': name})
    checklist = (args.base / 'work/source-checklist.html').read_text()
    if not re.search(r'Head:\s*(?:<code>)?' + re.escape(head) + r'(?:</code>)?', checklist):
        errors.append({'stage': 'generation_provenance', 'error': 'source checklist HTML has wrong head'})
    command = [sys.executable, str(args.base / 'work/verify_final_handoff.py'), '--repo', str(args.repo), '--base', str(args.base),
               '--report', str(args.report), '--git-mode', 'offline' if args.offline else 'required']
    result = subprocess.run(command)
    if result.returncode: errors.append({'stage': 'shared_validation', 'error': 'shared validator failed', 'details': result.returncode})
    print(json.dumps({'status': 'PASS' if not errors else 'FAIL', 'report': str(args.report), 'head': head, 'remote_sha': remote, 'errors': errors}, ensure_ascii=False, indent=2))
    raise SystemExit(0 if not errors else 1)

if __name__ == '__main__': main()
