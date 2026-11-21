const http2 = require('node:http2');
const fs = require('node:fs');

const server = http2.createSecureServer({
  pfx: fs.readFileSync('cert.pfx'),
  passphrase: 'benchpass',
});
server.on('stream', (stream) => {
  stream.additionalHeaders({
    ':status': 103,
    link: '</style.css>; rel=preload; as=style',
  });
  setTimeout(() => {
    stream.respond({ ':status': 200, 'content-length': 2 });
    stream.end('ok');
  }, 50);
});
server.listen(0, '127.0.0.1', () => {
  console.log('PORT ' + server.address().port);
});
setTimeout(() => process.exit(0), 30000);
