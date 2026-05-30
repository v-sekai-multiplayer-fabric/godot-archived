const wt = require('@fails-components/webtransport');
const fs = require('fs');
const path = require('path');

async function main() {
    const host = process.argv[2] || 'localhost';
    const port = parseInt(process.argv[3]) || 8443;
    const certHash = process.argv[4];

    if (!certHash) {
        console.error('Usage: node cassie-cli.js <host> <port> <cert_hash_b64>');
        console.error('  cert_hash_b64: SHA-256 hash of the DER cert, base64-encoded');
        console.error('');
        console.error('Example:');
        console.error('  node cassie-cli.js localhost 8443 te2I2KsOBwU0b7pFHMTL5MBuPBmXBjnelVejoMtVw+A=');
        process.exit(1);
    }

    const client = new wt.WebTransport(`https://${host}:${port}/cassie`, {
        serverCertificateHashes: [
            { algorithm: 'sha-256', value: Buffer.from(certHash, 'base64') }
        ]
    });

    client.closed.then(() => {
        console.log('[CLI] Connection closed');
    }).catch((err) => {
        console.error('[CLI] Connection error:', err.message);
        process.exit(1);
    });

    await client.ready;
    console.log('[CLI] Connected to', host + ':' + port);

    const stream = await client.createBidirectionalStream();
    const writer = stream.writable.getWriter();
    const reader = stream.readable.getReader();

    async function call(method, params = {}) {
        const req = JSON.stringify({ method, params }) + '\n';
        await writer.write(Buffer.from(req));

        const { value } = await reader.read();
        const lines = Buffer.from(value).toString('utf8').trim().split('\n');
        return JSON.parse(lines[lines.length - 1]);
    }

    // --- Status ---
    console.log('\n--- status ---');
    const status = await call('status');
    console.log(JSON.stringify(status, null, 2));

    // --- Echo ---
    console.log('\n--- echo ---');
    const echo = await call('echo', { hello: 'world' });
    console.log(JSON.stringify(echo, null, 2));

    // --- Triangulate (unit square in XY) ---
    console.log('\n--- triangulate ---');
    const boundary = [
        [0, 0, 0],
        [1, 0, 0],
        [1, 1, 0],
        [0, 1, 0]
    ];
    const tri = await call('triangulate', { boundary, target_edge_length: 0.3 });
    console.log(JSON.stringify(tri, null, 2));

    await writer.close();
    await client.close();
    console.log('\n[CLI] Done.');
}

main().catch(console.error);
