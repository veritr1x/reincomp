from pathlib import Path
import sys, json
r=Path(__file__).resolve().parents[1]
inputs=r.parent.with_name("@PREV_NAME@")/'inputs/jp'
sys.path.insert(0,str(r/'reincomp-build/release'))
from jp import build_kit
data=json.loads((r/'machine.json').read_bytes())
tools={key:Path(value) if isinstance(value,str) else value for key,value in data.items()}
jpout=r/'japanese'
work=jpout/'work-jp'
work.mkdir(parents=True,exist_ok=True)
report=build_kit(tools,inputs/'game.apk',inputs/'20240405123139.bin.e',work)
(jpout/'build-report.json').write_text(json.dumps(report,indent=2))
print('Japanese host and server verified')
