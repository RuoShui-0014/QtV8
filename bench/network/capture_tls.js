// 抓取一次真实的 TLS ClientHello（不完成握手），用于和离线模拟结果逐字段对比。
// 用法：node capture_tls.js <output-file>
const net = require('node:net');
const fs = require('node:fs');

const output = process.argv[2];
if (!output) {
  console.error('usage: node capture_tls.js <output-file>');
  process.exit(1);
}

const server = net.createServer((socket) => {
  let buffer = Buffer.alloc(0);
  socket.on('data', (chunk) => {
    buffer = Buffer.concat([buffer, chunk]);
    if (buffer.length < 5) return;
    const recordLength = buffer.readUInt16BE(3);
    if (buffer.length < 5 + recordLength) return;
    fs.writeFileSync(output, buffer.subarray(0, 5 + recordLength));
    socket.destroy();
    setImmediate(() => process.exit(0));
  });
  socket.on('error', () => {});
});

server.listen(0, () => {
  console.log('PORT ' + server.address().port);
});
setTimeout(() => process.exit(2), 30000);
