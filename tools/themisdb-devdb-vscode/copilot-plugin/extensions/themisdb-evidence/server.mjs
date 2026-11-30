import http from 'node:http';
import { csp, page } from './page.mjs';

export async function startServer() {
  const server = http.createServer((request, response) => {
    const port = server.address().port;
    if (request.headers.host !== `127.0.0.1:${port}` ||
        request.url !== '/' || !['GET', 'HEAD'].includes(request.method)) {
      response.writeHead(404, { 'Cache-Control': 'no-store', 'Content-Length': '0' });
      response.end();
      return;
    }
    response.writeHead(200, {
      'Content-Type': 'text/html; charset=utf-8',
      'Content-Length': Buffer.byteLength(page),
      'Content-Security-Policy': csp,
      'X-Content-Type-Options': 'nosniff',
      'Referrer-Policy': 'no-referrer',
      'Cache-Control': 'no-store',
      'Cross-Origin-Resource-Policy': 'same-origin'
    });
    response.end(request.method === 'HEAD' ? undefined : page);
  });
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', () => {
      server.removeListener('error', reject);
      resolve();
    });
  });
  return {
    url: `http://127.0.0.1:${server.address().port}/`,
    close: () => new Promise((resolve, reject) => {
      server.close(error => error ? reject(error) : resolve());
      server.closeAllConnections();
    })
  };
}
