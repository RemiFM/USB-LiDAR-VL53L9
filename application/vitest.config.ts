import { defineConfig } from 'vitest/config';

// Tests only: lets src/protocol/binary.test.ts import the shared golden vectors
// (firmware/tools/testdata/stream.bin) as an inline asset.
export default defineConfig({ assetsInclude: ['**/*.bin'] });
