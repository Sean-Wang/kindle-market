from pathlib import Path
import unittest,tempfile,subprocess,shutil,json,socket,time,urllib.request,urllib.error,re,copy,hashlib,concurrent.futures,struct
ROOT=Path(__file__).resolve().parents[1]
class NativeHTTP(unittest.TestCase):
 @classmethod
 def setUpClass(cls):
  cls.temp=tempfile.TemporaryDirectory(prefix='kindle-native-test-');cls.directory=Path(cls.temp.name)
  shutil.copy2(ROOT/'market-calendar.json',cls.directory/'market-calendar.json');shutil.copytree(ROOT/'ui',cls.directory/'ui');shutil.copy2(ROOT/'certs.pem',cls.directory/'certs.pem')
  cls.initial=json.loads((ROOT/'settings.json').read_text());(cls.directory/'settings.json').write_text(json.dumps(cls.initial))
  (cls.directory/'secrets.json').write_text(json.dumps({'finnhubKey':'TEST_KEY_ONLY_000000000'}))
  with socket.socket() as s:s.bind(('127.0.0.1',0));cls.port=s.getsockname()[1]
  cls.base='http://127.0.0.1:'+str(cls.port)
  cls.log=(cls.directory/'service.log').open('w')
  cls.process=subprocess.Popen([str(ROOT/'build/native/market-agent'),'--root',str(cls.directory),'--demo','--stay','--port',str(cls.port)],stdout=cls.log,stderr=cls.log)
  for i in range(100):
   try:
    with urllib.request.urlopen(cls.base+'/',timeout=1) as r:html=r.read().decode()
    cls.token=re.search('name="session-token" content="([a-f0-9]{64})"',html).group(1);return
   except Exception:
    if cls.process.poll() is not None:raise RuntimeError('本地服务未启动')
    time.sleep(.05)
  raise RuntimeError('本地服务启动超时')
 @classmethod
 def tearDownClass(cls):
  cls.process.terminate();cls.process.wait(timeout=20);cls.log.close();cls.temp.cleanup()
 def call(self,path,method='GET',body=None,token=True,extra=None):
  headers={}
  if token:headers['X-Session-Token']=self.token
  if body is not None:body=json.dumps(body).encode();headers['Content-Type']='application/json'
  if extra:headers.update(extra)
  request=urllib.request.Request(self.base+path,data=body,headers=headers,method=method)
  try:
   with urllib.request.urlopen(request,timeout=5) as response:return response.status,response.read(),response.headers
  except urllib.error.HTTPError as response:return response.code,response.read(),response.headers
 def setUp(self):self.assertEqual(self.call('/api/preferences','POST',self.initial)[0],200)
 def test_state_has_real_mode_boundaries(self):
  code,body,headers=self.call('/api/state');state=json.loads(body)
  self.assertEqual(code,200);self.assertEqual(state['mode'],'demo');self.assertEqual(state['rows'][0]['price'],731.9)
  self.assertNotIn(b'API_KEY',body);self.assertNotIn(b'TEST_KEY_ONLY',body);self.assertEqual(headers['Cache-Control'],'no-store')
 def test_manual_refresh_requires_token_and_rejects_demo_network(self):
  self.assertEqual(self.call('/api/refresh','POST',{},False)[0],403)
  self.assertEqual(self.call('/api/refresh','POST',{},True,{'Origin':'https://other.example'})[0],403)
  code,body,_=self.call('/api/refresh','POST',{})
  self.assertEqual(code,400);self.assertIn('演示模式',body.decode())
  self.assertEqual(json.loads(self.call('/api/state')[1])['networkRequests'],0)
 def test_private_files_are_not_served(self):
  for path in ['/secrets.json','/settings.json','/../secrets.json','/src/agent.c']:
   self.assertEqual(self.call(path)[0],404)
 def test_token_origin_and_host_are_required_for_changes(self):
  self.assertEqual(self.call('/api/preferences','POST',self.initial,False)[0],403)
  self.assertEqual(self.call('/api/preferences','POST',self.initial,True,{'Origin':'https://other.example'})[0],403)
  self.assertEqual(self.call('/api/preferences','POST',self.initial,True,{'Host':'other.example'})[0],403)
  self.assertEqual(self.call('/api/quit','POST',{},False)[0],403)
 def test_invalid_preferences_do_not_replace_saved_file(self):
  before=(self.directory/'settings.json').read_bytes()
  bad=copy.deepcopy(self.initial);bad['stocks'].append(bad['stocks'][0])
  self.assertEqual(self.call('/api/preferences','POST',bad)[0],400)
  bad=copy.deepcopy(self.initial);bad['displaySeconds']=0
  self.assertEqual(self.call('/api/preferences','POST',bad)[0],400)
  bad=copy.deepcopy(self.initial);bad['stocks'][0]['symbol']='../secret'
  self.assertEqual(self.call('/api/preferences','POST',bad)[0],400)
  self.assertEqual((self.directory/'settings.json').read_bytes(),before)
 def test_valid_watchlist_change_preserves_existing_authority(self):
  good=copy.deepcopy(self.initial);good['stocks'] += [{'symbol':'AAPL','name':'苹果'},{'symbol':'MSFT','name':'微软'},{'symbol':'NVDA','name':'英伟达'}]
  good['stocks'][0]['name']='<img src=x onerror=alert(1)>'
  code,body,_=self.call('/api/preferences','POST',good);state=json.loads(body)
  self.assertEqual(code,200);self.assertEqual(len(state['rows']),8);self.assertEqual(state['rows'][0]['price'],731.9)
  self.assertIsNone(state['rows'][5]['price']);self.assertIsNone(state['rows'][5]['changePercent'])
  self.assertEqual(json.loads((self.directory/'settings.json').read_text()),good)
 def test_thirty_stock_capacity_and_fixed_page_size(self):
  good=copy.deepcopy(self.initial);good['stocks'] += [{'symbol':'TEST'+str(i),'name':'容量验证'+str(i)} for i in range(25)]
  code,body,_=self.call('/api/preferences','POST',good);self.assertEqual(code,200)
  state=json.loads(body);self.assertEqual(len(state['rows']),30);self.assertEqual(state['settings']['pageSize'],6)
  saved=(self.directory/'settings.json').read_bytes();self.assertEqual(json.loads(saved),good)
  bad=copy.deepcopy(good);bad['stocks'].append({'symbol':'EXTRA','name':'超出上限'})
  self.assertEqual(self.call('/api/preferences','POST',bad)[0],400)
  for size in [5,8,10]:
   bad=copy.deepcopy(good);bad['pageSize']=size;self.assertEqual(self.call('/api/preferences','POST',bad)[0],400)
  self.assertEqual((self.directory/'settings.json').read_bytes(),saved)
  state=json.loads(self.call('/api/state')[1]);self.assertEqual(len(state['rows']),30)
 def test_page_is_local_and_token_is_not_api_key(self):
  _,body,headers=self.call('/');html=body.decode()
  self.assertNotIn('__SESSION_TOKEN__',html);self.assertNotIn('TEST_KEY_ONLY',html)
  self.assertIn('name="session-token"',html);self.assertIn("default-src 'self'",headers['Content-Security-Policy'])
  self.assertEqual(self.call('/app.js')[0],200);self.assertEqual(self.call('/app.css')[0],200)
 def test_parallel_reads_are_bounded(self):
  begin=time.monotonic()
  def read(i):
   with urllib.request.urlopen(self.base+'/api/state',timeout=4) as r:return r.status
  with concurrent.futures.ThreadPoolExecutor(max_workers=8) as executor:codes=list(executor.map(read,range(100)))
  self.assertEqual(codes,[200]*100);self.assertLess(time.monotonic()-begin,3)
 def test_excessive_content_is_rejected(self):
  with socket.create_connection(('127.0.0.1',self.port),timeout=3) as s:
   s.sendall(b'POST /api/preferences HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 999999\r\n\r\n')
   response=s.recv(4096)
  self.assertIn(b'400 Bad Request',response)
 def test_config_validation_is_available_without_network(self):
  r=subprocess.run([str(ROOT/'build/native/market-agent'),'--root',str(self.directory),'--check-config'],capture_output=True,text=True)
  self.assertEqual(r.returncode,0)
 def test_closed_market_stays_offline_after_local_reads_and_settings(self):
  with tempfile.TemporaryDirectory(prefix='kindle-closed-test-') as temp:
   folder=Path(temp)
   for name in ['settings.json','certs.pem','market-calendar.json']:shutil.copyfile(ROOT/name,folder/name)
   shutil.copytree(ROOT/'ui',folder/'ui');(folder/'secrets.json').write_text(json.dumps({'finnhubKey':'TEST_KEY_ONLY_0123456789'}))
   with socket.socket() as listener:listener.bind(('127.0.0.1',0));port=listener.getsockname()[1]
   base='http://127.0.0.1:'+str(port)
   with (folder/'service.log').open('w') as log:
    process=subprocess.Popen([str(ROOT/'build/native/market-agent'),'--root',str(folder),'--stay','--port',str(port)],stdout=log,stderr=log)
    try:
     state=None
     for attempt in range(100):
      try:
       with urllib.request.urlopen(base+'/api/state',timeout=1) as response:state=json.load(response)
       break
      except Exception:time.sleep(.05)
     self.assertIsNotNone(state)
     if state['market']['phase']!='closed':self.skipTest('当前处于交易或收盘补抓时段，边界已由离线时钟用例覆盖')
     self.assertEqual(state['market']['quoteScope'],'regular')
     self.assertIn(state['market']['tradingPhase'],['closed','pre_market','post_market','overnight','maintenance','schedule_unconfirmed','calendar_unavailable'])
     self.assertEqual(state['networkRequests'],0)
     with urllib.request.urlopen(base+'/',timeout=3) as response:html=response.read().decode()
     token=re.search('name="session-token" content="([a-f0-9]{64})"',html).group(1)
     request=urllib.request.Request(base+'/api/preferences',data=json.dumps(self.initial).encode(),headers={'Content-Type':'application/json','X-Session-Token':token},method='POST')
     with urllib.request.urlopen(request,timeout=3) as response:self.assertEqual(response.status,200)
     time.sleep(1)
     for attempt in range(10):
      with urllib.request.urlopen(base+'/api/state',timeout=3) as response:state=json.load(response)
      self.assertEqual(state['networkRequests'],0)
     self.assertEqual(state['market']['phase'],'closed')
    finally:process.terminate();process.wait(timeout=20)
 def test_arm_binary_has_no_dynamic_loader(self):
  data=(ROOT/'build/arm/market-agent').read_bytes();self.assertEqual(data[:4],b'\x7fELF');self.assertEqual(data[4],1)
  self.assertEqual(struct.unpack_from('<H',data,18)[0],40)
  offset=struct.unpack_from('<I',data,28)[0];size,count=struct.unpack_from('<HH',data,42)
  types=[struct.unpack_from('<I',data,offset+i*size)[0] for i in range(count)]
  self.assertNotIn(3,types);self.assertNotIn(2,types)
if __name__=='__main__':
 with (ROOT/'build/native/接口验证日志.txt').open('w') as log:
  result=unittest.TextTestRunner(stream=log,verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(NativeHTTP))
 print('设备本地接口验证：'+str(result.testsRun)+' 项，失败 '+str(len(result.failures)+len(result.errors))+' 项。')
 raise SystemExit(0 if result.wasSuccessful() else 1)
