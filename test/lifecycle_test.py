from pathlib import Path
import unittest,tempfile,subprocess,os,time,signal
ROOT=Path(__file__).resolve().parents[1];PACKAGE=ROOT/'release/kindle-market-device'
class Lifecycle(unittest.TestCase):
 def setUp(self):
  self.temp=tempfile.TemporaryDirectory(prefix='kindle-lifecycle-');self.root=Path(self.temp.name);self.base=self.root/'app';self.mock=self.root/'mock';self.mock.mkdir();(self.base/'bin').mkdir(parents=True);(self.base/'runtime').mkdir();(self.root/'version').write_text('Kindle 5.16.2.1.1');(self.root/'active').write_text('com.lab126.booklet.reader');(self.root/'sleep').write_text('0');self.child=None;self.agent_pid=0
  def script(path,body):path.write_text('#!/bin/sh\n'+body+'\n');path.chmod(0o755)
  script(self.mock/'uname','if [ "$1" = -m ]; then echo armv7l; else /usr/bin/uname "$@"; fi')
  script(self.mock/'id','echo 0')
  script(self.mock/'wget','exit 0')
  script(self.mock/'readlink','echo "$KM_FIXTURE_ROOT/app/bin/market-agent"')
  script(self.mock/'lipc-get-prop','case "$2" in activeApp) cat "$KM_FIXTURE_ROOT/active";; preventScreenSaver) cat "$KM_FIXTURE_ROOT/sleep";; state) echo active;; *) exit 1;; esac')
  script(self.mock/'lipc-set-prop','case "$2" in preventScreenSaver) printf "%s" "$3" > "$KM_FIXTURE_ROOT/sleep";; start) echo com.personal.kindlemarket > "$KM_FIXTURE_ROOT/active";; backward) echo com.lab126.booklet.reader > "$KM_FIXTURE_ROOT/active";; *) exit 1;; esac')
  script(self.base/'register-waf.sh','exit 0')
  script(self.base/'bin/market-agent','case "$*" in *--check-config*) exit 0;; esac\ntrap \'echo 已退出 > "$KM_FIXTURE_ROOT/agent-stopped"; exit 0\' TERM INT\necho 已启动 > "$KM_FIXTURE_ROOT/agent-started"\nwhile :; do /bin/sleep 0.1; done')
  for name in ['run.sh','rescue.sh']:
   text=(PACKAGE/'payload/kindle-market'/name).read_text().replace('BASE=/mnt/us/extensions/kindle-market','BASE='+str(self.base)).replace('/etc/prettyversion.txt',str(self.root/'version'));(self.base/name).write_text(text)
  self.env=os.environ.copy();self.env['PATH']=str(self.mock)+':'+self.env['PATH'];self.env['KM_FIXTURE_ROOT']=str(self.root)
  self.log=(self.root/'script.log').open('w')
 def until(self,callback,seconds=8):
  deadline=time.monotonic()+seconds
  while time.monotonic()<deadline:
   if callback():return
   time.sleep(.04)
  self.fail('启动退出脚本等待超时')
 def launch(self,original='0'):
  (self.root/'sleep').write_text(original);self.child=subprocess.Popen(['sh','-x',str(self.base/'run.sh')],stdout=self.log,stderr=self.log,env=self.env)
  self.until(lambda:(self.root/'active').read_text().strip()=='com.personal.kindlemarket' and (self.base/'runtime/agent.pid').exists())
  self.agent_pid=int((self.base/'runtime/agent.pid').read_text());self.until(lambda:'POWER=active' in (self.root/'script.log').read_text());self.assertEqual((self.root/'sleep').read_text(),'1')
 def tearDown(self):
  if self.child and self.child.poll() is None:self.child.terminate();self.child.wait(timeout=5)
  if self.agent_pid:
   try:os.kill(self.agent_pid,signal.SIGTERM)
   except ProcessLookupError:pass
  self.log.close();self.temp.cleanup()
 def test_leaving_app_restores_original_sleep_without_stealing_focus(self):
  self.launch();(self.root/'active').write_text('com.lab126.booklet.reader');self.child.wait(timeout=6)
  self.assertEqual((self.root/'sleep').read_text(),'0');self.assertEqual((self.root/'active').read_text().strip(),'com.lab126.booklet.reader');self.assertTrue((self.root/'agent-stopped').exists())
 def test_app_quit_returns_to_previous_reader(self):
  self.launch();os.kill(self.agent_pid,signal.SIGTERM);self.child.wait(timeout=6)
  self.assertEqual((self.root/'active').read_text().strip(),'com.lab126.booklet.reader');self.assertEqual((self.root/'sleep').read_text(),'0')
 def test_interrupted_wrapper_preserves_preexisting_sleep_value(self):
  self.launch('1');self.child.terminate();self.child.wait(timeout=6);self.assertEqual((self.root/'sleep').read_text(),'1');self.assertFalse((self.base/'runtime/original-sleep').exists())
 def test_recovery_after_uncatchable_exit_stops_only_own_process(self):
  self.launch();self.child.kill();self.child.wait(timeout=6);self.assertEqual((self.root/'sleep').read_text(),'1')
  result=subprocess.run(['sh',str(self.base/'rescue.sh')],env=self.env,capture_output=True,text=True)
  self.assertEqual(result.returncode,0);self.until(lambda:(self.root/'agent-stopped').exists());self.assertEqual((self.root/'sleep').read_text(),'0')
if __name__=='__main__':
 with (ROOT/'build/native/启动退出验证日志.txt').open('w') as log:result=unittest.TextTestRunner(stream=log,verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(Lifecycle))
 print('启动与休眠恢复模拟验证：'+str(result.testsRun)+' 项，失败 '+str(len(result.failures)+len(result.errors))+' 项。')
 raise SystemExit(0 if result.wasSuccessful() else 1)
