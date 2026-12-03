"""keysrun.py <T123_WATCH o -> <traza origen> <guion> --practice --deck ... --name X
Reproduce la columna p1.keys de <traza origen> (T123_KEYS_FROM) con el host de vigilancia;
el guion solo da la duración. Usa los menús de oracle_record.py."""
import sys, os
sys.path.insert(0, 'native/tools')
import oracle_record as o
o.HOST = o.ROOT / "artifacts/recomp" / o.SHA / "host-watch/th123_host.exe"
w = sys.argv.pop(1)
if w != '-': os.environ['T123_WATCH'] = w
os.environ['T123_KEYS_FROM'] = os.path.abspath(sys.argv.pop(1))
_parse = o.parse_script
o.parse_script = lambda p: ([], _parse(p)[1])
sys.argv[0] = 'oracle_record.py'
sys.exit(o.main())
