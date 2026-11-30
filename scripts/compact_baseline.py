# SPDX-License-Identifier: GPL-3.0-only
"""Validate one app-drive observation against independently held fixture bytes."""
import hashlib
import re


def app_drive_receipt(target, transcript, executable, expected_output):
    formats = {'linux': 'ELF64', 'windows': 'PE32+', 'macos': 'Mach-O64'}
    image_hash = hashlib.sha256(executable).hexdigest()
    if target == 'windows':
        expected_output = expected_output.replace(b'\n', b'\r\n')
    output_hash = hashlib.sha256(expected_output).hexdigest()
    lines = transcript.replace(b'\r\n', b'\n').decode(errors='replace').splitlines()
    expected_image = rf'{image_hash}\s+/tmp/built-{target}'
    if not any(re.fullmatch(expected_image, line) for line in lines):
        raise ValueError(f'{target}: missing guest executable digest')
    begin, end = (f'U2_{target}_{tag}' for tag in ('BEGIN', 'END'))
    if lines.count(begin) != 1 or lines.count(end) != 1:
        raise ValueError(f'{target}: ambiguous execution section')
    section = lines[lines.index(begin) + 1:lines.index(end)]
    statuses = [line.rstrip() for line in section if line.startswith('U2_STATUS')]
    outputs = [line.split() for line in section if line.endswith('/tmp/u2.out')]
    if statuses != ['U2_STATUS'] or outputs != [[output_hash, '/tmp/u2.out']]:
        raise ValueError(f'{target}: unexpected exit or stdout')
    if target == 'linux' and not any(line.startswith('COMPACT_LINUX_RESULT status=0 exited=1 exit=0 ') for line in section):
        raise ValueError('linux: missing clean interpreter exit')
    return dict(target=target, format=formats[target], arch='amd64', launcher='ryz app drive auto',
                workspace_grants=[], binary_sha256=image_hash, rc_status=statuses[0],
                guest_exit=0, stdout_sha256=output_hash, expected_output=True, diagnostics=section)
