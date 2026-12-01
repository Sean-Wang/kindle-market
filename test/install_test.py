from pathlib import Path
import unittest,tempfile,subprocess,shutil,json,importlib.util,os,sqlite3
from unittest import mock
ROOT=Path(__file__).resolve().parents[1];PACKAGE=ROOT/'release/kindle-market-device'
spec=importlib.util.spec_from_file_location('installer',ROOT/'tools/install-macos.py');installer=importlib.util.module_from_spec(spec);spec.loader.exec_module(installer)
class Installation(unittest.TestCase):
 def setUp(self):
  self.temp=tempfile.TemporaryDirectory(prefix='kindle-install-');self.root=Path(self.temp.name);self.mount=self.root/'device';(self.mount/'documents').mkdir(parents=True);(self.mount/'documents/我的书.txt').write_text('原书籍内容')
 def tearDown(self):self.temp.cleanup()
 def test_public_package_integrity(self):
  result=installer.verify_package(PACKAGE);self.assertEqual(result['target'],'PW3-5.16.2.1.1')
  self.assertFalse(any(p.name=='secrets.json' for p in PACKAGE.rglob('*')))
 def test_transfer_preserves_books_and_provisions_key_separately(self):
  dest=installer.copy_application(PACKAGE,self.mount,'TEST_KEY_0123456789012345')
  self.assertEqual((self.mount/'documents/我的书.txt').read_text(),'原书籍内容')
  self.assertEqual(json.loads((dest/'secrets.json').read_text())['finnhubKey'],'TEST_KEY_0123456789012345')
  self.assertEqual(installer.checksum(dest/'bin/market-agent'),installer.checksum(PACKAGE/'payload/kindle-market/bin/market-agent'))
  self.assertTrue((self.mount/'documents/自选行情.sh').exists())
 def test_existing_application_is_never_overwritten(self):
  existing=self.mount/'extensions/kindle-market';existing.mkdir(parents=True);(existing/'用户记录.txt').write_text('保留')
  with self.assertRaises(ValueError):installer.copy_application(PACKAGE,self.mount,'TEST_KEY_0123456789012345')
  self.assertEqual((existing/'用户记录.txt').read_text(),'保留')
 def test_same_name_book_is_never_overwritten(self):
  own=self.mount/'documents/自选行情.sh';own.write_text('原文件')
  with self.assertRaises(ValueError):installer.copy_application(PACKAGE,self.mount,'TEST_KEY_0123456789012345')
  self.assertEqual(own.read_text(),'原文件')
 def test_partial_transfer_rolls_back_only_owned_files(self):
  original_open=os.open
  def fail(path,*args,**kwargs):
   if Path(path).name=='行情自检.sh':raise OSError('模拟传输中断')
   return original_open(path,*args,**kwargs)
  with mock.patch.object(installer.os,'open',side_effect=fail):
   with self.assertRaises(OSError):installer.copy_application(PACKAGE,self.mount,'TEST_KEY_0123456789012345')
  self.assertFalse((self.mount/'extensions/kindle-market').exists());self.assertEqual((self.mount/'documents/我的书.txt').read_text(),'原书籍内容')
  self.assertEqual(sorted(p.name for p in (self.mount/'documents').iterdir()),['我的书.txt'])
 def test_low_space_does_not_start_copy(self):
  with mock.patch.object(installer.shutil,'disk_usage',return_value=shutil._ntuple_diskusage(100,99,1)):
   with self.assertRaises(ValueError):installer.copy_application(PACKAGE,self.mount,'TEST_KEY_0123456789012345')
  self.assertFalse((self.mount/'extensions').exists())
 def test_tampered_or_traversing_package_is_rejected(self):
  sample=self.root/'package';shutil.copytree(PACKAGE,sample)
  (sample/'payload/kindle-market/ui/app.js').write_text('损坏')
  with self.assertRaises(ValueError):installer.verify_package(sample)
  manifest=json.loads((sample/'manifest.json').read_text());manifest['files'][0]['path']='../外部文件';(sample/'manifest.json').write_text(json.dumps(manifest))
  with self.assertRaises(ValueError):installer.verify_package(sample)
 def test_key_file_requires_one_valid_entry(self):
  env=self.root/'密钥.env';env.write_text('FINNHUB_API_KEY=TEST_KEY_0123456789012345\n');self.assertEqual(installer.read_key(env),'TEST_KEY_0123456789012345')
  env.write_text('FINNHUB_API_KEY=a\nFINNHUB_API_KEY=b\n')
  with self.assertRaises(ValueError):installer.read_key(env)
class Registry(unittest.TestCase):
 def setUp(self):
  self.temp=tempfile.TemporaryDirectory(prefix='kindle-registry-');self.root=Path(self.temp.name);self.base=self.root/'app';(self.base/'runtime').mkdir(parents=True);self.database=self.root/'appreg.db';self.engine=self.root/'mesquite';self.engine.write_text('');self.engine.chmod(0o755)
 def tearDown(self):self.temp.cleanup()
 def schema(self,deny=False):
  db=sqlite3.connect(self.database);db.executescript("CREATE TABLE handlerIds (id TEXT PRIMARY KEY); CREATE TABLE properties (handlerId TEXT,name TEXT,value TEXT"+(", CHECK(name != 'unloadPolicy')" if deny else '')+"); INSERT INTO handlerIds VALUES ('other.app'); INSERT INTO properties VALUES ('other.app','command','preserve');");db.commit();db.close()
 def run_script(self):
  script=(PACKAGE/'payload/kindle-market/register-waf.sh').read_text().replace('BASE=/mnt/us/extensions/kindle-market','BASE='+str(self.base)).replace('DB=/var/local/appreg.db','DB='+str(self.database)).replace('/usr/bin/mesquite',str(self.engine))
  target=self.root/'register.sh';target.write_text(script);return subprocess.run(['sh',str(target)],capture_output=True,text=True)
 def test_registration_preserves_other_app_and_backups_first(self):
  self.schema();result=self.run_script();self.assertEqual(result.returncode,0)
  with sqlite3.connect(self.database) as db:self.assertEqual(db.execute("SELECT value FROM properties WHERE handlerId='other.app'").fetchone()[0],'preserve');self.assertEqual(db.execute("SELECT COUNT(*) FROM properties WHERE handlerId='com.personal.kindlemarket'").fetchone()[0],6)
  self.assertTrue((self.base/'runtime/appreg-before-install.sqlite').exists())
  self.assertEqual(self.run_script().returncode,0)
 def test_fullscreen_updates_only_owned_display_properties(self):
  self.schema();self.assertEqual(self.run_script().returncode,0)
  with sqlite3.connect(self.database) as db:
   db.execute("DELETE FROM properties WHERE handlerId='com.personal.kindlemarket' AND name IN ('default-chrome-style','searchbar-mode')");db.execute("INSERT INTO properties VALUES ('com.personal.kindlemarket','user-property','preserve')");db.commit()
  self.assertEqual(self.run_script().returncode,0)
  with sqlite3.connect(self.database) as db:
   self.assertEqual(db.execute("SELECT value FROM properties WHERE handlerId='com.personal.kindlemarket' AND name='default-chrome-style'").fetchone()[0],'NH')
   self.assertEqual(db.execute("SELECT value FROM properties WHERE handlerId='com.personal.kindlemarket' AND name='searchbar-mode'").fetchone()[0],'transient')
   self.assertEqual(db.execute("SELECT value FROM properties WHERE handlerId='com.personal.kindlemarket' AND name='user-property'").fetchone()[0],'preserve')
   self.assertEqual(db.execute("SELECT value FROM properties WHERE handlerId='other.app'").fetchone()[0],'preserve')
  self.assertEqual(self.run_script().returncode,0)
  with sqlite3.connect(self.database) as db:self.assertEqual(db.execute("SELECT COUNT(*) FROM properties WHERE handlerId='com.personal.kindlemarket'").fetchone()[0],7)
 def test_failed_fullscreen_update_keeps_existing_registration(self):
  self.schema(True)
  command=str(self.engine)+' -l com.personal.kindlemarket -c file://'+str(self.base)+'/waf/'
  with sqlite3.connect(self.database) as db:
   db.execute("INSERT INTO handlerIds VALUES ('com.personal.kindlemarket')");db.execute("INSERT INTO properties VALUES ('com.personal.kindlemarket','command',?)",(command,));db.commit()
  self.assertNotEqual(self.run_script().returncode,0)
  with sqlite3.connect(self.database) as db:
   self.assertEqual(db.execute("SELECT value FROM properties WHERE handlerId='com.personal.kindlemarket' AND name='command'").fetchone()[0],command)
   self.assertEqual(db.execute("SELECT COUNT(*) FROM properties WHERE handlerId='com.personal.kindlemarket'").fetchone()[0],1)
 def test_sql_failure_rolls_back_entire_registration(self):
  self.schema(True);result=self.run_script();self.assertNotEqual(result.returncode,0)
  with sqlite3.connect(self.database) as db:self.assertEqual(db.execute("SELECT COUNT(*) FROM handlerIds WHERE id='com.personal.kindlemarket'").fetchone()[0],0);self.assertEqual(db.execute("SELECT COUNT(*) FROM properties WHERE handlerId='com.personal.kindlemarket'").fetchone()[0],0)
 def test_foreign_command_is_not_replaced(self):
  self.schema()
  with sqlite3.connect(self.database) as db:db.execute("INSERT INTO properties VALUES ('com.personal.kindlemarket','command','foreign')");db.commit()
  self.assertNotEqual(self.run_script().returncode,0)
  with sqlite3.connect(self.database) as db:self.assertEqual(db.execute("SELECT value FROM properties WHERE handlerId='com.personal.kindlemarket' AND name='command'").fetchone()[0],'foreign')
if __name__=='__main__':
 with (ROOT/'build/native/安装与注册验证日志.txt').open('w') as log:result=unittest.TextTestRunner(stream=log,verbosity=2).run(unittest.TestSuite([unittest.defaultTestLoader.loadTestsFromTestCase(Installation),unittest.defaultTestLoader.loadTestsFromTestCase(Registry)]))
 print('安装与注册验证：'+str(result.testsRun)+' 项，失败 '+str(len(result.failures)+len(result.errors))+' 项。')
 raise SystemExit(0 if result.wasSuccessful() else 1)
