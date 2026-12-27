"""從 esp32 目錄使用。需已套用 tds3.patch 的專用工作副本。"""
from pathlib import Path
import shutil
here=Path(__file__).resolve().parent
p=Path("main")
for name in ['tools225.h','scenes.h','connect.h','desk.h','tc.h','screen.h','font.h','runner.c']:
 shutil.copy(here/name,p/name)
f=p/'main.c'
s=f.read_text()
if 'horizon_boot' not in s:
 assert 'void app_main(void) {' in s
 f.write_text(s.replace('void app_main(void) {','''extern bool horizon_boot(void);
void app_main(void) {
    if(horizon_boot()) return;'''))
f=p/'CMakeLists.txt'
if 'PRIVATE "runner.c"' not in f.read_text():
 with f.open('a') as out: out.write('\ntarget_sources(${COMPONENT_LIB} PRIVATE "runner.c")\n')

