#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Put build files straight onto a GitHub release, so CI needs no artifact
storage (which counts against the account's quota; release files don't).

  release-upload.py TAG [--title T] [--notes-file F] [--target SHA] [--latest] [FILE...]

Makes the release if there isn't one (not marked latest), replaces any file
of the same name already on it, and with --title or --notes-file sets those.
Several jobs can run it at once for the same release.

Needs GH_TOKEN (a token with contents: write) and GITHUB_REPOSITORY; only
Python's standard library, so it runs on any runner, Mac and Windows too.
"""
import json
import os
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

API = os.environ.get('GITHUB_API_URL', 'https://api.github.com')
REPO = os.environ['GITHUB_REPOSITORY']
TOKEN = os.environ['GH_TOKEN']


def call(method, url, data=None, ctype='application/json'):
    body = json.dumps(data).encode() if isinstance(data, dict) else data
    req = urllib.request.Request(url, data=body, method=method, headers={
        'Authorization': 'Bearer ' + TOKEN,
        'Accept': 'application/vnd.github+json',
        'X-GitHub-Api-Version': '2022-11-28',
        **({'Content-Type': ctype} if body is not None else {}),
    })
    try:
        with urllib.request.urlopen(req, timeout=600) as r:
            raw = r.read()
            return r.status, json.loads(raw) if raw else None
    except urllib.error.HTTPError as e:
        raw = e.read()
        try:
            return e.code, json.loads(raw)
        except ValueError:
            return e.code, {'message': raw.decode(errors='replace')}


def release(tag, title, notes, target):
    for _ in range(5):
        st, r = call('GET', f'{API}/repos/{REPO}/releases/tags/{urllib.parse.quote(tag)}')
        if st == 200:
            return r
        d = {'tag_name': tag, 'name': title or tag, 'body': notes or '', 'make_latest': 'false'}
        if target:
            d['target_commitish'] = target
        st, r = call('POST', f'{API}/repos/{REPO}/releases', d)
        if st == 201:
            # Two jobs can each make one in the same second: the first made stays, and the others go.
            time.sleep(4)
            st, every = call('GET', f'{API}/repos/{REPO}/releases?per_page=20')
            same = [x for x in every if x['tag_name'] == tag] if st == 200 else []
            if same and min(x['id'] for x in same) != r['id']:
                call('DELETE', f'{API}/repos/{REPO}/releases/{r["id"]}')
                return min(same, key=lambda x: x['id'])
            return r
        time.sleep(3)          # (another job made it meanwhile: look again)
    sys.exit(f'Could not find or make release {tag}: {r}')


def main():
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__)
    tag, title, notes, target, files, latest = a[0], None, None, None, [], False
    i = 1
    while i < len(a):
        if a[i] == '--latest':
            latest = True
            i += 1
            continue
        if a[i] in ('--title', '--notes-file', '--target'):
            v = a[i + 1]
            if a[i] == '--title':
                title = v
            elif a[i] == '--notes-file':
                notes = open(v, encoding='utf-8').read()
            else:
                target = v
            i += 2
        else:
            files.append(a[i])
            i += 1
    rel = release(tag, title, notes, target)
    edit = {}
    if title:
        edit['name'] = title
    if notes is not None:
        edit['body'] = notes
    if latest:
        edit['make_latest'] = 'true'      # (the app's releases are the repository's latest, never the server's)
    if edit:
        st, r = call('PATCH', f'{API}/repos/{REPO}/releases/{rel["id"]}', edit)
        if st != 200:
            sys.exit(f'Could not update release {tag}: {r}')
    for f in files:
        name = os.path.basename(f)
        st, assets = call('GET', f'{API}/repos/{REPO}/releases/{rel["id"]}/assets?per_page=100')
        for asset in assets if st == 200 else []:
            if asset['name'] == name:
                call('DELETE', f'{API}/repos/{REPO}/releases/assets/{asset["id"]}')
        up = rel['upload_url'].split('{')[0] + '?name=' + urllib.parse.quote(name)
        with open(f, 'rb') as fh:
            st, r = call('POST', up, fh.read(), 'application/octet-stream')
        if st != 201:
            sys.exit(f'Could not upload {name}: {r}')
        print(f'{name} -> {tag}')


if __name__ == '__main__':
    main()
