import { describe, expect, it } from 'vitest';
import { asPluginPreset, presetSections } from './pluginPresets';

describe('asPluginPreset', () => {
  it('keeps a name and a group', () => {
    expect(asPluginPreset({ name: 'Hall', group: 'Rooms', extra: 1 })).toEqual({
      name: 'Hall',
      group: 'Rooms',
    });
    expect(asPluginPreset({ name: 'Hall', group: '' })).toEqual({ name: 'Hall' });
  });

  it('refuses anything else', () => {
    for (const bad of [undefined, null, 'Hall', 3, {}, { name: 3 }, { name: '' }])
      expect(asPluginPreset(bad)).toBeUndefined();
  });
});

describe('presetSections', () => {
  it('groups neighbours and keeps each index', () => {
    expect(
      presetSections([{ name: 'A' }, { name: 'B', group: 'G' }, { name: 'C', group: 'G' }]),
    ).toEqual([
      { group: '', presets: [{ index: 0, name: 'A' }] },
      {
        group: 'G',
        presets: [
          { index: 1, name: 'B' },
          { index: 2, name: 'C' },
        ],
      },
    ]);
  });
});
