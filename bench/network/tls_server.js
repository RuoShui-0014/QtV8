const https = require('node:https');
const fs = require('node:fs');
const path = require('node:path');

const server = https.createServer(
  {
    pfx: fs.readFileSync(path.join(__dirname, 'cert.pfx')),
    passphrase: 'benchpass',
    maxVersion: 'TLSv1.2',
  },
  (req, res) => {
    res.writeHead(200, {
      'Content-Length': 2,
      Connection: 'keep-alive',
    });
    res.end('ok');
  }
);
server.listen(0, '127.0.0.1', () => {
  console.log('PORT ' + server.address().port);
});
setTimeout(() => process.exit(0), 120000);
