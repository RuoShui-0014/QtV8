// 抓取真实浏览器的 HTTP/2 首批帧（TLS 解密后），用于 Akamai 指纹对比。
// 用法：node capture_h2.js <output-file> [pfx-file]
const tls = require('node:tls');
const fs = require('node:fs');

const output = process.argv[2];
const pfxFile = process.argv[3] || 'cert.pfx';
if (!output) {
  console.error('usage: node capture_h2.js <output-file> [pfx]');
  process.exit(1);
}

const server = tls.createServer(
  {
    pfx: fs.readFileSync(pfxFile),
    passphrase: 'benchpass',
    ALPNProtocols: ['h2'],
  },
  (socket) => {
    let buffer = Buffer.alloc(0);
    let timer = null;
    const finish = () => {
      if (buffer.length > 0) {
        fs.writeFileSync(output, buffer);
      }
      socket.destroy();
      process.exit(0);
    };
    socket.on('data', (chunk) => {
      buffer = Buffer.concat([buffer, chunk]);
      if (buffer.length >= 1200) {
        finish();
      } else if (timer === null) {
        timer = setTimeout(finish, 400);
      }
    });
    socket.on('error', () => {});
    // 服务端 SETTINGS（空），促使客户端继续发送 HEADERS 等帧。
    socket.write(Buffer.from([0, 0, 0, 4, 0, 0, 0, 0, 0]));
  }
);

server.listen(0, '127.0.0.1', () => {
  console.log('PORT ' + server.address().port);
});
setTimeout(() => process.exit(2), 30000);
