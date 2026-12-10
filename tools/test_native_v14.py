"""Offline native regression runner: never opens devices or serial ports."""
from pathlib import Path
import subprocess,os,sys
ROOT=Path(__file__).resolve().parents[1];os.chdir(ROOT)
OUT=ROOT/'docs/v1.4';OUT.mkdir(exist_ok=True)
os.environ.update(ZIG_GLOBAL_CACHE_DIR=str(ROOT/'.tools/zig-cache'),ZIG_LOCAL_CACHE_DIR=str(ROOT/'.tools/zig-local'))
zig=str(ROOT/'.tools/zig-windows-x86_64-0.13.0/zig.exe')
selected=sys.argv[1:]
suites={
 'material_flow_runtime':([],[]),
 'ble_reconnect_runtime':(['tests/ble_stubs'],[]),
 'display_scheduling_runtime':(['tests/stubs'],['src/aquarium/aquarium.cpp']),
 'pour_runtime':(['tests/stubs'],['src/aquarium/aquarium.cpp']),
 'feeder_runtime':(['tests/native_stubs'],[]),
 'feed_burst_runtime':(['tests/native_stubs'],[]),
 'imu_timing_runtime':(['tests/native_stubs'],[]),
 'net_runtime':(['tests/native_stubs'],[]),
 'feeder_display_runtime':(['tests/native_stubs'],[]),
 'frame_transfer_runtime':(['tests/stubs'],['src/aquarium/aquarium.cpp']),
 'clock_seconds_runtime':(['tests/stubs'],['src/aquarium/aquarium.cpp']),
 'creature_runtime':(['tests/stubs'],['src/aquarium/aquarium.cpp']),
 'roster_runtime':(['tests/stubs'],['src/aquarium/aquarium.cpp']),
 'scoop_animation_runtime':(['tests/stubs'],['src/aquarium/aquarium.cpp']),
 'direction_runtime':(['tests/native_stubs'],[]),
 'pour_unlock_runtime':(['tests/native_stubs'],[]),
 'mailbox_runtime':(['tests/mailbox_stubs','tests/stubs','tests/native_stubs'],['src/aquarium/aquarium.cpp']),
 'display_policy_compile':(['tests/stubs'],[]),
 'network_policy_compile':(['tests/stubs'],[]),
 'pour_policy_compile':(['tests/stubs'],[]),
 'settings_validation_compile':(['tests/stubs'],[]),
 'growth_motion_compile':(['tests/stubs'],[]),
}
failed=[]
for name,(incs,extra) in suites.items():
 if selected and name not in selected:continue
 compile_only=name.endswith('_compile');output=OUT/(name+('.o' if compile_only else '.exe'))
 args=[zig,'c++','-std=c++17','-O2']
 for inc in incs:args+=['-I',inc]
 args+=['tests/'+name+'.cpp']+extra+(['-c'] if compile_only else [])+['-o',str(output)]
 print('RUN',name,flush=True)
 with (OUT/('test-'+name+'.log')).open('w',encoding='utf-8') as log:
  log.write(' '.join(args)+'\n');log.flush()
  c=subprocess.run(args,stdout=log,stderr=subprocess.STDOUT)
  if c.returncode==0 and not compile_only:c=subprocess.run([str(output)],stdout=log,stderr=subprocess.STDOUT)
  ok=c.returncode==0;log.write('\nRESULT '+('PASS' if ok else 'FAIL')+'\n')
 print('PASS' if ok else 'FAIL',name,flush=True)
 if not ok:failed.append(name);print((OUT/('test-'+name+'.log')).read_text('utf-8')[-3500:],flush=True)
print('FAILED:',failed);sys.exit(bool(failed))
