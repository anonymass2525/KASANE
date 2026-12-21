"""Re-run the locked offline comparison against a clean copy of 66fd049a."""
import argparse
from pathlib import Path
from stimuli import ROOT, FROZEN, b
from measure import study
from evaluate import evaluate, GROUPS
from guards import verify
from candidate import candidate

if __name__ == '__main__':
    cli = argparse.ArgumentParser()
    cli.add_argument('base', type=Path)
    cli.add_argument('out', type=Path)
    args = cli.parse_args()
    assert b.digest((args.base/'Engine.h').read_bytes()) == FROZEN
    args.out.mkdir(parents=True, exist_ok=True)
    chosen=args.out/'proposal'
    candidate(args.base,chosen)
    assert (ROOT/'src/Engine.h').read_bytes()==(chosen/'Engine.h').read_bytes()
    for label,src in [('old',args.base),('new',chosen)]:
        study(src,args.out/label,GROUPS)
    evaluate(args.out)
    verify(args.base,args.out,True)
    print('PASS full R02 offline verification')
