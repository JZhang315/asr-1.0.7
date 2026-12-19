'use strict';
// Password prompt without echo (TTY), falling back to reading a line from piped stdin.

const readline = require('readline');

let pipedLines = null;
function readPipedLine() {
  if (!pipedLines) {
    pipedLines = new Promise((resolve) => {
      const chunks = [];
      process.stdin.on('data', (c) => chunks.push(c));
      process.stdin.on('end', () => resolve(Buffer.concat(chunks).toString('utf8').split(/\r?\n/)));
    });
  }
  return pipedLines.then((lines) => lines.shift() ?? '');
}

function promptHidden(question) {
  if (!process.stdin.isTTY) { process.stderr.write(question + '\n'); return readPipedLine(); }
  return new Promise((resolve) => {
    const rl = readline.createInterface({ input: process.stdin, output: process.stderr, terminal: true });
    rl._writeToOutput = (s) => { if (s.includes(question)) process.stderr.write(question); };
    rl.question(question, (answer) => { rl.close(); process.stderr.write('\n'); resolve(answer); });
  });
}

async function promptNewPassword() {
  const p1 = await promptHidden('New password: ');
  const p2 = await promptHidden('Repeat password: ');
  if (p1 !== p2) throw new Error('passwords do not match');
  if (p1.length < 8) throw new Error('password must be at least 8 characters');
  return p1;
}

module.exports = { promptHidden, promptNewPassword };
