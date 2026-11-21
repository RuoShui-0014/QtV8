const http = require('node:http');

const server = http.createServer((req, res) => {
  if (typeof res.writeEarlyHints === 'function') {
    res.writeEarlyHints({ link: '</style.css>; rel=preload; as=style' });
  }
  setTimeout(() => {
    res.writeHead(200, { 'Content-Length': 2 });
    res.end('ok');
  }, 50);
});
server.listen(0, '127.0.0.1', () => {
  console.log('PORT ' + server.address().port);
});
setTimeout(() => process.exit(0), 30000);
