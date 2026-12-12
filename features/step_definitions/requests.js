// Step definitions for generic HTTP request testing and response validation
import assert from 'assert';
import { When, Then } from '@cucumber/cucumber';

When(/^I request \/(.*)$/, async function (path) {
  await this.reprocessAndLoadData();
  await new Promise((resolve, reject) => {
    this.requestUrl(path, (err, res, body) => {
      if (err) return reject(err);
      this.response = res;
      this.body = body;
      resolve();
    });
  });
});

When(/^I POST to \/(.*) with body$/, async function (path, body) {
  await this.reprocessAndLoadData();
  await new Promise((resolve, reject) => {
    this.postUrl(path, body, (err, res, responseBody) => {
      if (err) return reject(err);
      this.response = res;
      this.body = responseBody;
      resolve();
    });
  });
});

Then(/^I should get a response/, function () {
  this.ShouldGetAResponse();
});

Then(/^response should be flatbuffers$/, function () {
  assert.equal(this.response.statusCode, 200);
  const contentType = this.response.headers['content-type'] || '';
  assert.ok(
    contentType.includes('flatbuffers'),
    `expected a flatbuffers response, got "${contentType}"`,
  );
  assert.ok(this.body.length);
});

Then(/^the JSON response should be$/, function (expected) {
  assert.strictEqual(this.response.statusCode, 200);
  assert.deepStrictEqual(JSON.parse(this.body), JSON.parse(expected));
});

Then(/^response should be valid JSON$/, function (callback) {
  this.ShouldBeValidJSON(callback);
});

Then(/^response should be well-formed$/, function () {
  this.ShouldBeWellFormed();
});

Then(/^status code should be (.+)$/, function (code, callback) {
  try {
    this.json = JSON.parse(this.body);
  } catch(e) {
    return callback(e);
  }
  assert.equal(this.json.code, code);
  callback();
});

Then(/^status message should be "(.*?)"$/, function (message, callback) {
  try {
    this.json = JSON.parse(this.body);
  } catch(e) {
    return callback(e);
  }
  assert(this.json.status_message, message);
  callback();
});

Then(/^response should be a well-formed route$/, function () {
  this.ShouldBeWellFormed();
  assert.equal(this.json.code, 'ok');
  assert.ok(Array.isArray(this.json.routes));
  assert.ok(Array.isArray(this.json.waypoints));
});

Then(/^"([^"]*)" should return code (\d+)$/, function (binary, code) {
  assert.ok(this.processError instanceof Error);
  assert.equal(this.processError.process, binary);
  assert.equal(parseInt(this.processError.code), parseInt(code));
});