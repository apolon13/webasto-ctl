"""Exercise the actual Mac bridge without accessing hardware, secrets or Rightech."""
import hashlib
import hmac
import json
from pathlib import Path
import sys
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import mock_bridge as bridge

base='webasto/box01/'
def packet(body,channel="web/cmd",dup=False,retain=False):
    return SimpleNamespace(payload=body,topic=base+channel,dup=dup,retain=retain)
for p in (packet(b'WEB ON',retain=True),packet(b'WEB ON',dup=True),packet(b'START 30'),
          packet(b'WEB ON\n'),packet(b'PHONE','v2/cmd'),packet(b'WEB ON','real/cmd')):
    assert not bridge.valid(p,base)
assert bridge.valid(packet(b'STOP','v2/cmd',dup=True),base)

class Finished(Exception):
    pass
class Broker:
    def username_pw_set(self,*args):pass
    def tls_set_context(self,*args):pass
    def connect(self,*args,**kwargs):pass
    def loop_start(self):
        self.on_connect(self,None,None,SimpleNamespace(is_failure=False),None)
        self.on_message(self,None,packet(b'WEB ON',retain=True))
        self.on_message(self,None,packet(b'WEB ON'))
    def subscribe(self,topics):
        assert topics==[(base+'v2/cmd',1),(base+'web/cmd',1)]
    def is_connected(self):return True
    def disconnect(self):pass
    def loop_stop(self):pass
    def publish(self,topic,payload,qos,retain):
        assert topic==base+'web/reply' and payload==b'MOCK WEB ON'
        assert qos==1 and not retain
        raise Finished

class Port:
    def __init__(self):
        self.buffer=[]
        self.received=[]
    def reset_input_buffer(self):pass
    def write(self,line):
        if line==b'BRIDGE\n':
            self.nonce=('%032x'%len(self.received)).encode()
            self.buffer.append(b'BRIDGE MOCK '+self.nonce)
            return
        tag,cmd=line.rstrip().split(b' ',1)
        expected=hmac.new(b'test-key',self.nonce+b' '+cmd,hashlib.sha256).hexdigest()[:32]
        assert tag==b'@'+expected.encode()
        self.received.append(cmd)
        self.buffer.append(b'RELAY web MOCK WEB ON' if cmd==b'WEB ON' else b'BRIDGE READY')
    def readline(self):
        return self.buffer.pop(0) if self.buffer else b''

port=Port()
cfg=dict(base=base,host='mqtts://dev.rightech.io:8883',client='mock',user='mock',password='mock',bridgeKey='test-key')
with patch.object(bridge,'config',return_value=cfg),patch.object(bridge.mqtt,'Client',return_value=Broker()),patch.object(bridge.time,'sleep'):
    try:bridge.run(port)
    except Finished:pass
assert port.received==[b'HELLO',b'PING',b'WEB ON']
print('PASS: simulated serial and MQTT, challenge, filtering, command, reply')
