// Keep only versions returned by successful writes. Cleanup must not delete another writer's revision.
export function ruleClient(client) {
  const versions = new Map();
  return {
    async create(definition) {
      const version = JSON.parse(
        await client.call("rule.create", { definition }),
      );
      versions.set(version.rule_id, version);
      return version.rule_id;
    },
    async update(id, definition) {
      const version = JSON.parse(
        await client.call("rule.update", { ...versions.get(id), definition }),
      );
      versions.set(id, version);
    },
    async remove(id) {
      await client.call("rule.remove", versions.get(id));
      versions.delete(id);
    },
    async clear() {
      for (const id of [...versions.keys()]) {
        await this.remove(id);
      }
    },
  };
}
