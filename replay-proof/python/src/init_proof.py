"""The recording's init.file: setup() and teardown() leave marker files, so the
proof can see that both ran."""


def setup():
  with open('setup.marker', 'w', encoding='utf-8') as f:
    f.write('setup ran\n')


def teardown():
  with open('teardown.marker', 'w', encoding='utf-8') as f:
    f.write('teardown ran\n')


def fail_setup():
  raise RuntimeError('setup failed on purpose')


def fail_teardown():
  raise RuntimeError('teardown failed on purpose')
