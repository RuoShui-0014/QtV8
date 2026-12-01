// Local HTTPS server supporting HTTP/2 (ALPN h2) and HTTP/1.1 fallback.
// Usage: node h2_server.js
// Prints "PORT <port>".
const fs = require('fs');
const http2 = require('http2');
const path = require('path');

const pfx = fs.readFileSync(path.join(__dirname, 'cert.pfx'));
const body = 'x'.repeat(64);

const server = http2.createSecureServer(
  {
    pfx,
    passphrase: 'benchpass',
    allowHTTP1: true,
  },
  (req, res) => {
    res.writeHead(200, {
      'content-type': 'text/plain',
      'content-length': Buffer.byteLength(body),
    });
    res.end(body);
  }
);

server.on('error', (error) => {
  console.error(error);
  process.exit(1);
});

server.listen(0, '127.0.0.1', () => {
  console.log('PORT ' + server.address().port);
});
