static const char *message_channel_page(void)
{
    return "<!doctype html><title>Web script fixture</title><p id=r>Waiting for messages</p><script>"
           "var ch=new MessageChannel(), posted=false, seen=0, row=document.getElementById('r');"
           "var value={n:1,bytes:new Uint8Array([7])};value.self=value;"
           "var text=new Text('Hi'), note=document.createComment('a'), pi=document.createProcessingInstruction('build','ready');"
           "note.data='b';if(!(text instanceof CharacterData)||text.data!=='Hi'||text.length!==2||"
           "!(note instanceof Comment)||note.nodeValue!=='b'||!(new Comment() instanceof Comment)||"
           "!(CDATASection.prototype instanceof Text)||!(pi instanceof ProcessingInstruction)||pi.target!=='build'||pi.data!=='ready')"
           "throw Error('CharacterData');"
           "ch.port2.postMessage(value);value.n=9;value.bytes[0]=9;"
           "try{ch.port2.postMessage(function(){})}catch(e){if(e.name==='DataCloneError')posted=true}"
           "ch.port1.addEventListener('message',function(e){"
           "if(!posted||e.target!==ch.port1||this!==ch.port1||!(e instanceof MessageEvent))throw Error('dispatch');"
           "if(!seen++ && e.data.n===1 && e.data.self===e.data && e.data.bytes[0]===7)ch.port2.postMessage('second');"
           "else if(e.data==='second' && seen===2){ch.port1.close();ch.port2.postMessage('closed');"
           "row.textContent='Queued FIFO cloned messages';}});ch.port1.start();</script>";
}
