// Step definitions for testing basic routing API functionality
import assert from 'node:assert/strict';
import { When, Given } from '@cucumber/cucumber';
import flatbuffers from 'flatbuffers';
import { osrm } from '../support/fbresult.js';


When(/^I route I should get$/, async function (table) {
  await this.WhenIRouteIShouldGet(table);
});

When(/^I check (?:destination signs|step references) in JSON and FlatBuffers$/, async function (table) {
  await this.reprocessAndLoadData();
  for (const row of table.hashes()) {
    const nodes = [row.from, row.to].map(name => this.findNodeByName(name));
    const request = output => new Promise((resolve, reject) => {
      this.requestRoute(nodes, [], [], { output }, (err, res, body) => {
        if (err) return reject(err);
        resolve(body);
      });
    });
    const steps = JSON.parse(await request('json')).routes[0].legs[0].steps;
    const bytes = Buffer.from(await request('flatbuffers'), 'latin1');
    const result = osrm.engine.api.fbresult.FBResult.getRootAsFBResult(new flatbuffers.ByteBuffer(bytes));
    const leg = result.routes(0).legs(0);
    assert.equal(leg.stepsLength(), steps.length);
    if (row.step === undefined) assert.equal(steps.length, 2);
    for (const i of row.step === undefined ? [0, 1] : [Number(row.step)]) {
      const step = steps[i];
      const fb = leg.steps(i);
      const context = `${row.from} to ${row.to}, step ${i}`;
      for (const key of ['ref', 'exits', 'destinations']) {
        if (!(key in row)) continue;
        assert.equal(step[key], row[key] || undefined, `${context}, ${key}`);
        assert.equal(fb[key](), row[key] || null, `${context}, ${key}`);
      }
      for (const [key, field] of [
        ['refs', 'refs'],
        ['exit_refs', 'exitRefs'],
        ['destination_names', 'destinationNames'],
        ['destination_refs', 'destinationRefs'],
        ['destination_refs_to', 'destinationRefsTo'],
        ['destination_names_to', 'destinationNamesTo'],
      ]) {
        const expected = row[key] ? JSON.parse(row[key]) : undefined;
        assert.deepEqual(step[key], expected, `${context}, ${key}`);
        const values = Array.from({ length: fb[`${field}Length`]() }, (_, j) => fb[field](j));
        assert.deepEqual(values, expected || [], `${context}, ${field}`);
      }
    }
  }
});

When(/^I check the signed fork group from (\w) to (\w) in FlatBuffers$/, async function (from, to) {
  const nodes = [from, to].map(name => this.findNodeByName(name));
  const body = await new Promise((resolve, reject) => {
    this.requestRoute(nodes, [], [], { output: 'flatbuffers' }, (err, res, data) => {
      if (err) return reject(err);
      resolve(data);
    });
  });
  const bytes = new flatbuffers.ByteBuffer(Buffer.from(body, 'latin1'));
  const leg = osrm.engine.api.fbresult.FBResult.getRootAsFBResult(bytes).routes(0).legs(0);
  assert.equal(leg.stepsLength(), 4);
  assert.deepEqual([0, 1, 2, 3].map(i => leg.steps(i).followSigns()), [0, 2, 0, 0]);
  assert.equal(leg.steps(2).destinationNames(0), 'Terminal 2');
});

// Runs routing test multiple times for performance testing
When(/^I route (\d+) times I should get$/, async function (n, table) {
  for (let i = 0; i < n; i++) {
    await this.WhenIRouteIShouldGet(table);
  }
});

// Sets skip_waypoints parameter for routing requests
Given(/^skip waypoints$/, function (callback) {
  this.queryParams['skip_waypoints'] = true;
  callback();
});

When(/^I check the intersection indices on these routes$/, async function (table) {
  await this.reprocessAndLoadData();
  for (const row of table.hashes()) {
    const nodes = [row.from, row.to].map(name => this.findNodeByName(name));
    const via = this.findNodeByName(row.via);
    const body = await new Promise((resolve, reject) => {
      this.requestRoute(nodes, [], [], { steps: 'true' }, (err, res, data) => {
        if (err) return reject(err);
        resolve(data);
      });
    });
    const steps = JSON.parse(body).routes[0].legs[0].steps;
    const fork = steps.flatMap(step => step.intersections).find(
      i => i.location[0] === Number(via.lon) && i.location[1] === Number(via.lat),
    );
    const context = `${row.from} to ${row.to} via ${row.via}`;
    assert.ok(fork, context);
    assert.equal(fork.in, Number(row.in), `${context} incoming index`);
    assert.equal(fork.out, Number(row.out), `${context} outgoing index`);
    assert.equal(fork.entry[fork.out], true, `${context} exit allowed`);
  }
});
