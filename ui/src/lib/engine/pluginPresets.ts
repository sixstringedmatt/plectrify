import type { PluginPreset } from './types';

/** A preset name read back from a rig file, which anyone may have edited. */
export function asPluginPreset(value: unknown): PluginPreset | undefined {
  if (typeof value !== 'object' || value === null) return undefined;
  const { name, group } = value as Partial<PluginPreset>;
  if (typeof name !== 'string' || name === '') return undefined;
  return { name, ...(typeof group === 'string' && group !== '' ? { group } : {}) };
}

export interface PresetSection {
  group: string;
  presets: Array<{ index: number; name: string }>;
}

/** The list as it is shown: consecutive presets of one group under one
    heading. Each keeps its place in the engine's list, which is what loads it. */
export function presetSections(presets: PluginPreset[]): PresetSection[] {
  const sections: PresetSection[] = [];
  presets.forEach((p, index) => {
    const group = p.group ?? '';
    let section = sections.at(-1);
    if (section?.group !== group) {
      section = { group, presets: [] };
      sections.push(section);
    }
    section.presets.push({ index, name: p.name });
  });
  return sections;
}
