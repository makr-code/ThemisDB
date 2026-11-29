import { CanvasError, createCanvas, joinSession } from '@github/copilot-sdk/extension';
import declaration from './extension.json' with { type: 'json' };
import { createInstances } from './instances.mjs';

const instances = createInstances();
const handlers = {
  replace_board: ({ instanceId, input }) => {
    try { return instances.replace(instanceId, input); }
    catch (error) { throw new CanvasError('invalid_input', error.message); }
  },
  get_board: ({ instanceId }) => {
    try { return instances.get(instanceId); }
    catch (error) { throw new CanvasError('not_found', error.message); }
  }
};

await joinSession({
  canvases: declaration.canvases.map(canvas => createCanvas({
    ...canvas,
    actions: canvas.actions.map(action => ({ ...action, handler: handlers[action.name] })),
    open: async ({ instanceId, input }) => {
      if (!input || typeof input !== 'object' || Array.isArray(input) || Object.keys(input).length) {
        throw new CanvasError('invalid_input', 'Open requires an empty object.');
      }
      try { return { title: canvas.displayName, url: await instances.open(instanceId) }; }
      catch { throw new CanvasError('internal_error', 'Unable to start the evidence canvas.'); }
    },
    onClose: async ({ instanceId }) => {
      try { await instances.close(instanceId); }
      catch { throw new CanvasError('internal_error', 'Unable to close the evidence canvas.'); }
    }
  }))
});
