"""Audit the full journal against the selected drain checks and report counts by mode."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import sys

if __package__:
    from . import tiers
else:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    from parallel_backend import tiers


def inventory(rows, tasks):
    remaining = {task['name']: task for task in tasks}
    counts = defaultdict(Counter)
    for row in rows:
        name = row['name']
        task = remaining.pop(name, None)
        if task is None or task != row['task'] or row['complete'] is not True:
            raise ValueError('unknown, duplicate, mismatched or incomplete record: ' + name)
        fair = tiers.configuration(task).fair
        if row['semantic']['configuration']['cfg']['fair'] is not fair:
            raise ValueError('drain selection differs from the journal: ' + name)
        kind = 'mutant' if task['mut'] else 'control' if task['control'] else 'base'
        totals = counts[kind, task['model']]
        totals['records'] += 1
        totals['scc'] += int(fair)
        if row['violations']:
            totals['failed'] += 1
            if any(v['category'].startswith('L1:') for v in row['violations']):
                if not any(tag.startswith('fair.witness.FAIR:') for tag in row['coverage']):
                    raise ValueError('missing fair-cycle witness: ' + name)
                totals['scc_fair' if fair else 'stutter_fair'] += 1
        elif row.get('acyclic') is True:
            totals['acyclic_pass'] += 1
        elif row.get('acyclic') is False and fair:
            totals['cyclic_pass'] += 1
        else:
            # An incomplete cycle check cannot be accepted as a regression baseline,
            # including in stale and HB modes or after replacing the expected records.
            raise ValueError('unclassified passing graph: ' + name)
    if remaining:
        raise ValueError('missing full-tier record: ' + min(remaining))
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('journal', type=Path)
    with parser.parse_args().journal.open(encoding='utf-8') as stream:
        counts = inventory((json.loads(line) for line in stream), tiers.full())
    fields = ('records', 'scc', 'failed', 'scc_fair', 'stutter_fair', 'acyclic_pass', 'cyclic_pass')
    print('kind', 'mode', *fields, sep='\t')
    for (kind, mode), totals in sorted(counts.items()):
        print(kind, mode, *(totals[field] for field in fields), sep='\t')


if __name__ == '__main__':
    main()
