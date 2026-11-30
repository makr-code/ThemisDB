import { startServer } from './server.mjs';
import { evaluateBoard } from './board.mjs';

export function createInstances(start = startServer) {
  const instances = new Map();
  return {
    async open(id) {
      let instance = instances.get(id);
      if (!instance) {
        instance = { board: null, server: start() };
        instances.set(id, instance);
      }
      try {
        return (await instance.server).url;
      } catch (error) {
        if (instances.get(id) === instance) instances.delete(id);
        throw error;
      }
    },
    replace(id, input) {
      const instance = instances.get(id);
      if (!instance) throw new Error('Canvas instance is not open.');
      const board = evaluateBoard(input);
      instance.board = board;
      return structuredClone(board);
    },
    get(id) {
      const instance = instances.get(id);
      if (!instance) throw new Error('Canvas instance is not open.');
      return structuredClone(instance.board);
    },
    async close(id) {
      const instance = instances.get(id);
      if (!instance) return;
      instances.delete(id);
      const server = await instance.server;
      await server.close();
    }
  };
}
