"""Test the single-service disposable Data policy without opening any real seed."""
from hes_symbol_seed import JOB, variant

base = {f'example.service{i}': True for i in range(28)}
result = variant(base)
assert result.pop(JOB) is True and result == base and JOB not in base
for invalid in (None, [], {}, dict(list(base.items())[1:]), {**base, 'extra': True},
                {**base, 'example.service0': 1}, {**base, 'example.service1': False},
                {**dict(list(base.items())[1:]), JOB: True}):
    try:
        variant(invalid)
    except AssertionError:
        continue
    raise AssertionError('accepted malformed baseline')
print('Temporary Data policy: one additional job, immutable input, mismatched baselines rejected')
