// 接受连接但永不响应的 TCP 服务器（用于请求超时路径测试）。
// 用法：node hang_server.js   -> 输出 "PORT <port>"
const net = require('net');
const server = net.createServer((socket) => {
  socket.on('data', () => {});
  socket.on('error', () => {});
});
server.listen(0, '127.0.0.1', () => {
  console.log('PORT ' + server.address().port);
  process.stdout.write('');
});
