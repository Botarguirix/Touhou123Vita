import sys, os
sys.path.insert(0, 'native/tools')
import oracle_record as o
o.HOST = o.ROOT / "artifacts/recomp" / o.SHA / "host-watch/th123_host.exe"
os.environ['T123_WATCH'] = sys.argv.pop(1)
sys.argv[0] = 'oracle_record.py'
sys.exit(o.main())
