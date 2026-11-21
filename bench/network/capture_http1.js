// 抓取一次 HTTP/1.1 请求的原始头顺序，用于浏览器头顺序对比。
// 用法：node capture_http1.js <output-json>
const http = require('node:http');
const fs = require('node:fs');

const output = process.argv[2];
if (!output) {
  console.error('usage: node capture_http1.js <output-json>');
  process.exit(1);
}

const server = http.createServer((req, res) => {
  fs.writeFileSync(output, JSON.stringify(req.rawHeaders, null, 2));
  res.writeHead(200, { 'Content-Length': 2 });
  res.end('ok');
  setImmediate(() => process.exit(0));
});
server.listen(0, '127.0.0.1', () => {
  console.log('PORT ' + server.address().port);
});
setTimeout(() => process.exit(2), 30000);
