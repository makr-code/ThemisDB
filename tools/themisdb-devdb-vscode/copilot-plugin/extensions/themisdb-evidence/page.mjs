import { createHash } from 'node:crypto';
import { evaluateBoard } from './board.mjs';

function client(evaluate) {
  const form = document.querySelector('form');
  const source = document.querySelector('#board');
  const output = document.querySelector('#output');
  const status = document.querySelector('#status');
  form.addEventListener('submit', event => {
    event.preventDefault();
    try {
      if (source.value.length > 12000) throw new Error('Input is too large.');
      const parsed = JSON.parse(source.value);
      const result = evaluate(parsed && Object.hasOwn(parsed, 'input') ? parsed.input : parsed);
      output.textContent = JSON.stringify(result, null, 2);
      status.textContent = 'Board displayed locally. Observations are not verified.';
    } catch (error) {
      output.textContent = '';
      status.textContent = `Cannot display board: ${error.message}`;
    }
  });
  document.querySelector('#clear').addEventListener('click', () => {
    source.value = '';
    output.textContent = '';
    status.textContent = 'Local view cleared.';
  });
}

const script = `(${client.toString()})(${evaluateBoard.toString()});`.replace(/\r\n?/g, '\n');
const scriptHash = createHash('sha256').update(script).digest('base64');
export const csp = `default-src 'none'; script-src 'sha256-${scriptHash}'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'; frame-ancestors *`;
export const page = `<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>ThemisDB Evidence Board</title><style>
body{font:16px system-ui,sans-serif;max-width:65rem;margin:2rem auto;padding:0 1rem;line-height:1.5}
textarea,pre{box-sizing:border-box;width:100%;font:0.9rem monospace}textarea{min-height:12rem}
pre{white-space:pre-wrap;overflow-wrap:anywhere}button{padding:.5rem;margin:.5rem .5rem .5rem 0}
:focus-visible{outline:3px solid #1976d2;outline-offset:2px}
</style></head><body>
<main><h1>ThemisDB Evidence Board</h1>
<p>Only explicitly supplied observations are shown. This board does not read a database or verify provenance, repository identity, freshness, or completeness.</p>
<p>For privacy, the agent board and this local view are separate. Copy the result of <code>get_board</code> or <code>replace_board</code> into the field below to display it. Nothing is sent back to the server or saved. Do not paste secrets or private text.</p>
<form><label for="board">Board JSON</label><textarea id="board" spellcheck="false" maxlength="12000"></textarea>
<div><button type="submit">Display board</button><button type="button" id="clear">Clear local view</button></div></form>
<p id="status" role="status" aria-live="polite">No board displayed.</p><pre id="output" aria-label="Evidence board"></pre>
</main><script>${script}</script></body></html>`;
