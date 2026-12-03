// Captured crop margins are percentages of the original eye, not of the image.
export function cropPreviewGeometry(snapshot) {
  if (!snapshot) return {width:800,height:450,image:{x:0,y:0,width:800,height:450},partial:false};
  const {width: imageWidth, height: imageHeight, crop} = snapshot;
  const width = imageWidth / ((100 - crop.left - crop.right) / 100);
  const height = imageHeight / ((100 - crop.top - crop.bottom) / 100);
  return {
    width, height,
    image:{x:width * crop.left / 100,y:height * crop.top / 100,width:imageWidth,height:imageHeight},
    partial:Object.values(crop).some(value => value > 0),
  };
}
