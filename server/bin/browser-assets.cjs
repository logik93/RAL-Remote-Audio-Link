const {copyFileSync} = require('node:fs');
const {join} = require('node:path');
const server = join(__dirname, '..');
copyFileSync(join(server, 'node_modules/opus-decoder/dist/opus-decoder.min.js'),
             join(server, 'public/opus-decoder.min.js'));
