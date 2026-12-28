// SPDX-License-Identifier: Apache-2.0
// Host control: same script on a desktop Vulkan driver with the "webgpu" npm package.
const {create,globals}=require('webgpu');Object.assign(globalThis,globals);module.exports={create};
