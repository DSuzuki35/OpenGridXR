import test from 'node:test';
import assert from 'node:assert/strict';
import { cropPreviewGeometry } from '../src/components/crop-preview-geometry.mjs';

test('full-eye screenshot preserves its original aspect ratio', () => {
  const geometry = cropPreviewGeometry({width:2000,height:1800,crop:{left:0,right:0,top:0,bottom:0}});
  assert.equal(geometry.width,2000);
  assert.equal(geometry.height,1800);
  assert.deepEqual(geometry.image,{x:0,y:0,width:2000,height:1800});
  assert.equal(geometry.partial,false);
});

test('already cropped screenshot occupies only its captured part of the full eye', () => {
  const geometry = cropPreviewGeometry({width:1400,height:1260,crop:{left:10,right:20,top:5,bottom:25}});
  assert.ok(Math.abs(geometry.width-2000)<1e-8);
  assert.ok(Math.abs(geometry.height-1800)<1e-8);
  assert.ok(Math.abs(geometry.image.x-200)<1e-8);
  assert.ok(Math.abs(geometry.image.y-90)<1e-8);
  assert.equal(geometry.image.width,1400);
  assert.equal(geometry.image.height,1260);
  assert.equal(geometry.partial,true);
});

test('reference illustration retains the existing landscape canvas', () => {
  assert.deepEqual(cropPreviewGeometry(null),{
    width:800,height:450,image:{x:0,y:0,width:800,height:450},partial:false,
  });
});
