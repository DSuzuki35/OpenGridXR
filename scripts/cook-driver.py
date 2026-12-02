"""Cook the approved Blender driver study to bounded GPU-skinning data.

Blender 4.5: --background --python scripts/cook-driver.py -- --model fpe2
Source geometry/rig provenance: assets/drivers/NOTICE.md. No Blender runtime needed.
"""
import argparse, hashlib, json, math, struct, sys
from pathlib import Path
from typing import NamedTuple
import bpy
import numpy as np
from mathutils import Matrix, Vector
sys.path.insert(0,str(Path(__file__).resolve().parent))
from driver_cloth import cloth_maps, fit_sleeve_cuffs

parser = argparse.ArgumentParser()
parser.add_argument('--source', type=Path, default=Path(__file__).resolve().parents[1] / 'assets/drivers')
parser.add_argument('--model', choices=['ascher-artura', 'fpe2', 'artemis', 'x29-plus'], required=True)
parser.add_argument('--output', type=Path, default=Path(__file__).resolve().parents[1] / 'assets/drivers')
args = parser.parse_args(sys.argv[sys.argv.index('--')+1:])
source, model = args.source, args.model
bpy.ops.wm.open_mainfile(filepath=str(source/'driver-source.blend'))
right=bpy.data.objects['Right hand - Valve anatomical grip rig']
left=bpy.data.objects['Left hand - mirrored anatomical grip rig']
body=bpy.data.objects['DRIVER RIG - wheel-local grips']
# Authored widths and grip placements in metres. For Artemis and X29+ the
# palm offsets come from each vendor model's handle cross section at the grasp.
width, grip_offset, seat_advance = {
    'ascher-artura': (.30, (0,0,0), .08),
    'fpe2': (.31, (.006,.014,.001), .09),
    'artemis': (.2894436, (-.016,.039,-.030), .052),
    'x29-plus': (.29136555, (-.016,.049,.010), .052),
}[model]
grip_height={'artemis': -.034, 'x29-plus': .006}.get(model)
compact_grip=grip_height is not None

def fit_adult_arm_bind():
    # Match the adult-sized gloves and torso by lengthening the source's
    # short upper arms once in the bind pose. Sleeve vertices and the deform
    # bones both move; every steering pose uses the same rigid arm lengths.
    sleeve=bpy.data.objects['Arms - visibility independent']
    rings,around=41,32
    assert len(sleeve.data.vertices)==2*rings*around
    edits={}
    for side in ('L','R'):
        bones={name:body.data.bones[name+'.'+side] for name in
               ('upperarm01','upperarm02','lowerarm01','lowerarm02','wrist')}
        shoulder=bones['upperarm01'].head_local.copy()
        elbow=bones['lowerarm01'].head_local.copy()
        wrist=bones['wrist'].head_local.copy()
        upper,lower=elbow-shoulder,wrist-elbow
        extra_upper=upper.normalized()*.285-upper
        extra_lower=lower.normalized()*.242-lower
        def retarget(position,lower_arm):
            if lower_arm:
                fraction=(position-elbow).dot(lower)/lower.length_squared
                return position+extra_upper+extra_lower*max(0,min(fraction,1))
            fraction=(position-shoulder).dot(upper)/upper.length_squared
            return position+extra_upper*max(0,min(fraction,1))
        # Ring order follows the side of the sleeve; the elbow is between
        # rings 21 and 22 (the same transition used by the skin weights).
        for vertex in sleeve.data.vertices:
            if (vertex.co.x>0)!=(side=='L'):
                continue
            ring=(vertex.index//around)%rings
            vertex.co=retarget(vertex.co,ring>21)
        for name,bone in bones.items():
            lower_arm=name.startswith('lowerarm')
            if name=='wrist':
                head=bone.head_local+extra_upper+extra_lower
                tail=bone.tail_local+extra_upper+extra_lower
            else:
                head=retarget(bone.head_local,lower_arm)
                tail=retarget(bone.tail_local,lower_arm)
            edits[bone.name]=(head,tail)
    sleeve.data.update()
    bpy.context.view_layer.objects.active=body
    bpy.ops.object.mode_set(mode='EDIT')
    for name,(head,tail) in edits.items():
        bone=body.data.edit_bones[name]
        bone.head=head
        bone.tail=tail
    bpy.ops.object.mode_set(mode='OBJECT')
    bpy.context.view_layer.update()

def shape_forearm():
    # The source sleeve tapers in a straight line from 44 mm radius at the
    # elbow to 26 mm at the wrist: a bare, thin forearm inside a gauntlet that
    # is far wider. A suited forearm keeps its muscle belly for the first third
    # below the elbow and still fills the glove cuff. Widen each ring about
    # its own centre; ring centres, lengths, weights and UVs are unchanged.
    sleeve=bpy.data.objects['Arms - visibility independent']
    rings,around=41,32
    assert len(sleeve.data.vertices)==2*rings*around
    elbow_ring,wrist_ring=22,40
    for start in range(0,len(sleeve.data.vertices),around):
        ring=(start//around)%rings
        if ring<elbow_ring:
            continue
        t=(ring-elbow_ring)/(wrist_ring-elbow_ring)
        belly=min(1,t/.25)
        belly=belly*belly*(3-2*belly)
        scale=1+.10*belly+.08*t
        vertices=sleeve.data.vertices[start:start+around]
        center=sum((v.co for v in vertices),Vector())/around
        for vertex in vertices:
            vertex.co=center+(vertex.co-center)*scale
    sleeve.data.update()

if compact_grip:
    fit_adult_arm_bind()
shape_forearm()
fit_sleeve_cuffs(bpy.data.objects['Arms - visibility independent'],body)
x,y,z=grip_offset
if any(grip_offset):
    right.matrix_world.translation+=Vector((x,y,z))
    left.matrix_world.translation+=Vector((-x,y,z))
# Bring the seat forward so the arms can reach the crossed grips without
# lengthening either segment.
body.location.y += seat_advance
for obj in bpy.data.objects:
    if obj.type == 'MESH' and obj.name.startswith(('Arms -', 'Torso -', 'Legs -')):
        obj.location.y += seat_advance
bpy.context.view_layer.update()
center=Vector((0,.46,.365))
neutral={h.name:h.matrix_world.copy() for h in [right,left]}
conversion = Matrix(((1/width,0,0,0),(0,0,1/width,-center.z/width),
                     (0,-1/width,0,center.y/width),(0,0,0,1)))
mirror = Matrix.Diagonal((-1,1,1,1))
rest = json.loads((source/'grasp-poses.json').read_text())['Rest']['right']
grips = {h.name:{p.name:p.matrix_basis.copy() for p in h.pose.bones} for h in [right,left]}

def wrap_grips(wheel_file):
    """Fit both hands around this wheel's actual handles.

    The authored grip is one generic half-open pose laid over the front of the
    handle, with the handle passing through the finger roots. Here the glove's
    palm-side surface is brought onto the wheel surface: a pattern search
    moves the hand a little (three translations and a turn around the measured
    handle axis) and flexes every finger joint about its own authored axis,
    minimising the gap between palm-side glove points and the wheel while
    penalising any glove point inside it. Joint limits, a distal-joint
    coupling and similar neighbouring knuckles keep the result a hand.
    Releases still blend to the Rest pose.
    """
    from mathutils import Quaternion
    from mathutils.bvhtree import BVHTree
    data=wheel_file.read_bytes()
    version,vertex_count,index_count=struct.unpack_from('<3I',data,8)
    start=64 if version==8 else 32
    mesh=np.frombuffer(data,'<f4',vertex_count*9,start).reshape(vertex_count,9)
    tris=np.frombuffer(data,'<u4',index_count,start+vertex_count*36).reshape(-1,3).copy()
    xyz,normals=mesh[:,:3],mesh[:,3:6]
    face=np.cross(xyz[tris[:,1]]-xyz[tris[:,0]],xyz[tris[:,2]]-xyz[tris[:,0]])
    flipped=(face*normals[tris].sum(1)).sum(1)<0
    tris[flipped]=tris[flipped][:,[0,2,1]]
    to_world=np.array(conversion.inverted())
    world=xyz @ to_world[:3,:3].T + to_world[:3,3]
    tree=BVHTree.FromPolygons(world.tolist(),tris.tolist(),all_triangles=True)
    def depth_mm(point):
        # Signed distance to the wheel: negative inside its outward-wound shells.
        location,normal,_,distance=tree.find_nearest(point)
        return 1000*(distance if (point-location).dot(normal)>=0 else -distance)

    hand=right
    glove=hand.children[0]
    to_armature=hand.matrix_world.inverted() @ glove.matrix_world
    normal_to_armature=to_armature.to_3x3().inverted().transposed()
    names=[g.name for g in glove.vertex_groups]
    fingers=('index','middle','ring','pinky')
    flexion={}
    for bone in hand.pose.bones:
        if bone.name in rest and bone.name[-3] in '012' and bone.name.startswith('finger_'):
            basis=Matrix(rest[bone.name])
            axis,angle=(basis.inverted() @ grips[hand.name][bone.name]).to_quaternion().to_axis_angle()
            flexion[bone.name]=(basis.to_quaternion(),Vector(axis),angle,grips[hand.name][bone.name].translation.copy(),basis.to_scale())
    # A bone runs along its local +Y; flexing about `axis` carries its tip
    # towards axis x Y, which is therefore the palm side of that segment.
    palm_side={name:Vector(f[1]).cross(Vector((0,1,0))).normalized() for name,f in flexion.items()}
    middle=hand.data.bones['finger_middle_0_r']
    palm_normal=middle.matrix_local.to_3x3() @ palm_side['finger_middle_0_r']
    samples={}
    for vertex in glove.data.vertices:
        best=max(vertex.groups,key=lambda g:g.weight)
        if best.weight<.5:
            continue
        bone=hand.data.bones[names[best.group]]
        inverse=bone.matrix_local.inverted()
        local=inverse @ (to_armature @ vertex.co)
        normal=(normal_to_armature @ vertex.normal).normalized()
        if bone.name in palm_side:
            facing=(inverse.to_3x3() @ normal).dot(palm_side[bone.name])
        elif bone.name=='wrist_r' or bone.name.endswith('_meta_r'):
            facing=normal.dot(palm_normal)
        else:
            facing=0
        samples.setdefault(bone.name,[]).append((local,facing>.35))
    for name,points in samples.items():
        samples[name]=points[::max(1,len(points)//40)]  # an even sample bounds the search time
    def glove_points():
        for name,points in samples.items():
            matrix=hand.matrix_world @ hand.pose.bones[name].matrix
            for local,palmar in points:
                yield matrix @ local,palmar

    # Measure the handle under the palm. Its surface normals are all
    # perpendicular to its axis; nearby vertices give the cross-section centre.
    bone_point=lambda name:hand.matrix_world @ hand.pose.bones[name].head
    centre=np.array((bone_point('wrist_r')+bone_point('finger_middle_0_r'))*.5)
    for radius in (.045,.035,.03,.03):
        centre=world[np.linalg.norm(world-centre,axis=1)<radius].mean(0)
    local=np.linalg.norm(world[tris].mean(1)-centre,axis=1)<.04
    area_normals=np.cross(world[tris[local,1]]-world[tris[local,0]],world[tris[local,2]]-world[tris[local,0]])
    handle_axis=Vector(np.linalg.eigh(area_normals.T @ area_normals)[1][:,0].tolist())
    handle_centre=Vector(centre.tolist())

    origin=hand.matrix_world.copy()
    joints=[f'finger_{finger}_{joint}_r' for finger in fingers for joint in (0,1,2)]+['finger_thumb_1_r','finger_thumb_2_r']
    limit={0:(-10,88),1:(0,108),2:(0,72)}
    # A larger turn bends the wrist enough to kink the cuff end of the forearm sleeve.
    bounds=[(-.025,.025)]*3+[(math.radians(-3),math.radians(3))]
    for name in joints:
        if 'thumb' in name:
            authored=math.degrees(flexion[name][2])
            bounds.append((math.radians(authored*.3),math.radians(authored+40 if name[-3]=='1' else 65)))
        else:
            bounds.append(tuple(math.radians(v) for v in limit[int(name[-3])]))
    state=[0,0,0,0]+[min(max(math.radians(5),lo),hi) if 'thumb' not in name else flexion[name][2]*.6
                     for name,(lo,hi) in zip(joints,bounds[4:])]
    def pose_hand(values):
        hand.matrix_world=(Matrix.Translation(Vector(values[:3])) @ Matrix.Translation(handle_centre) @
                           Matrix.Rotation(values[3],4,handle_axis) @ Matrix.Translation(-handle_centre) @ origin)
        for name,angle in zip(joints,values[4:]):
            rotation,axis,_,location,scale=flexion[name]
            hand.pose.bones[name].matrix_basis=Matrix.LocRotScale(location,rotation @ Quaternion(axis,angle),scale)
        bpy.context.view_layer.update()
    def cost(values):
        pose_hand(values)
        gap=inside=palmar_count=count=0
        for point,palmar in glove_points():
            d=depth_mm(point)
            count+=1
            inside+=max(0,-d-.3)**2
            if palmar:
                palmar_count+=1
                gap+=min(max(d,0),20)**2
        # The balance is deliberate: a stiffer penalty pins the hand in its
        # authored place with the fingers laid over the front of the handle.
        total=gap/palmar_count+60*inside/count
        degrees=[math.degrees(v) for v in values[4:]]
        for f in range(4):
            mcp,pip,dip=degrees[3*f:3*f+3]
            total+=.004*(dip-.6*pip)**2
            if f:
                total+=.004*(mcp-degrees[3*f-3])**2
        total+=sum(v*v for v in values[:3])/.025**2
        return total
    steps=[.004]*3+[math.radians(3)]+[math.radians(12)]*len(joints)
    best=cost(state)
    first=best
    rounds=0
    while steps[-1]>math.radians(.7) and rounds<60:
        rounds+=1
        improved=False
        for i in range(len(state)):
            for direction in (1,-1):
                trial=list(state)
                trial[i]=min(max(state[i]+direction*steps[i],bounds[i][0]),bounds[i][1])
                if trial[i]==state[i]:
                    continue
                value=cost(trial)
                if value<best-1e-6:
                    state,best,improved=trial,value,True
                    break
        if not improved:
            steps=[v*.5 for v in steps]
    pose_hand(state)
    points=list(glove_points())
    depths=[depth_mm(q) for q,_ in points]
    palmar=[d for d,(_,is_palmar) in zip(depths,points) if is_palmar]
    report={'handShiftMm':[round(v*1000,1) for v in state[:3]],'aroundHandleDegrees':round(math.degrees(state[3]),1),
            'fingerDegrees':{name[7:-2]:round(math.degrees(v),1) for name,v in zip(joints,state[4:])},
            'cost':[round(first,2),round(best,2)],'rounds':rounds,
            'palmSidePointsWithin3mm':round(sum(abs(d)<3 for d in palmar)/len(palmar),3),
            'deepestPenetrationMm':round(-min(depths),2),
            'handleAxis':[round(v,3) for v in handle_axis],'handleCentre':[round(v,4) for v in handle_centre]}
    solved=hand.matrix_world.copy()
    # Both hands share the solved pose; the mirrored rig uses the same bone bases.
    for name in joints:
        for target in (right,left):
            grips[target.name][name]=hand.pose.bones[name].matrix_basis.copy()
            target.pose.bones[name].matrix_basis=grips[target.name][name]
    left.matrix_world=mirror @ solved @ origin.inverted() @ mirror @ left.matrix_world
    bpy.context.view_layer.update()
    for target in (right,left):
        neutral[target.name]=target.matrix_world.copy()
    return report

# Artemis and X29+ have their own driver and are fitted to their handles.
# The shared GSI driver keeps the generic grip because its five wheels differ.
# On the Artura the fitted hand bends the wrist past the 45 degree limit that
# is asserted for every steering pose below, so it keeps its authored grip.
grip_report=wrap_grips(source.parent/'wheels'/f'{model}.agm') if compact_grip else None
print('COOK_GRIP',json.dumps(grip_report))

seam_spacing=.036
seam_stations=tuple(seam_spacing*i for i in range(-5,6))
elbow_ring_position=.5375

def seam_name(side,index):
    return f'elbowSeam{index:02d}.{side}'

def create_elbow_deformers():
    sleeve=bpy.data.objects['Arms - visibility independent']
    rings,around=41,32
    assert len(sleeve.data.vertices)==2*rings*around
    axes={}
    ring_centers=[
        sum((sleeve.data.vertices[i].co for i in range(start,start+around)),Vector())/around
        for start in range(0,len(sleeve.data.vertices),around)
    ]
    for side in ('L','R'):
        shoulder=body.data.bones['upperarm01.'+side].head_local.copy()
        elbow=body.data.bones['lowerarm01.'+side].head_local.copy()
        wrist=body.data.bones['wrist.'+side].head_local.copy()
        upper,lower=elbow-shoulder,wrist-elbow
        hinge=upper.cross(lower).normalized()
        groups=[sleeve.vertex_groups.new(name=seam_name(side,i)) for i in range(len(seam_stations))]
        for index,station in enumerate(seam_stations):
            direction=(upper if station<0 else lower).normalized()
            origin=elbow+direction*station
            axes[(side,index)]=(origin,origin+direction*.025)
        for vertex in sleeve.data.vertices:
            if (vertex.co.x>0)!=(side=='L'):
                continue
            ring=(vertex.index//around)%rings
            along=ring/(rings-1)-elbow_ring_position
            length_per_ring=upper.length/elbow_ring_position if along<0 else lower.length/(1-elbow_ring_position)
            station=along*length_per_ring
            fade=max(0,min(1,(.176-abs(station))/.049))
            direction=(upper if station<0 else lower).normalized()
            inside=hinge.cross(direction)
            radial=(vertex.co-ring_centers[vertex.index//around]).normalized()
            around_weight=max(0,min(1,(radial.dot(inside)+.64)/1.18))
            inner_weight=around_weight*around_weight*(3-2*around_weight)
            # Keep the outer shell around the actual elbow joint at deep
            # bends. The inner fold follows more of the rounded centerline.
            weight=fade*fade*(3-2*fade)*(.16+.84*inner_weight)
            if weight<=1e-4:
                continue
            # Two neighboring sections support each cross-section. Blend
            # back to the shaft skinning at the ends of the elbow region.
            position=station/seam_spacing+5
            lo=int(position)
            fraction=position-lo
            original=[(w.group,w.weight) for w in vertex.groups]
            for group,old in original:
                sleeve.vertex_groups[group].add([vertex.index],old*(1-weight),'REPLACE')
            groups[lo].add([vertex.index],weight*(1-fraction),'REPLACE')
            groups[lo+1].add([vertex.index],weight*fraction,'REPLACE')
    bpy.context.view_layer.objects.active=body
    bpy.ops.object.mode_set(mode='EDIT')
    for (side,index),(head,tail) in axes.items():
        seam=body.data.edit_bones.new(seam_name(side,index))
        seam.head=head
        seam.tail=tail
        seam.parent=body.data.edit_bones['upperarm02.'+side]
    bpy.ops.object.mode_set(mode='OBJECT')
    bpy.context.view_layer.update()

if compact_grip:
    create_elbow_deformers()

def point(name):return body.data.bones[name].head_local.copy()

def segment(name,start,end,rotation=None):
    bone=body.data.bones[name]
    r=rotation if rotation is not None else (bone.tail_local-bone.head_local).rotation_difference(end-start).to_matrix()
    m=(r @ bone.matrix_local.to_3x3()).to_4x4();m.translation=start
    body.pose.bones[name].matrix=m
    bpy.context.view_layer.update()

def hinge_frame(forward,normal):
    return Matrix((normal,forward,normal.cross(forward))).transposed()

def connected_arm_rotations(rest_upper,rest_forearm,upper,forearm,hand_axis):
    # The same bend-plane normal must reach both sides of the elbow. Two
    # independent shortest rotations can twist the sleeve across the joint.
    source_normal=rest_upper.cross(rest_forearm).normalized()
    normal=upper.cross(forearm).normalized()
    upper_hinge=hinge_frame(upper,normal) @ hinge_frame(rest_upper,source_normal).transposed()
    lower_hinge=hinge_frame(forearm,normal) @ hinge_frame(rest_forearm,source_normal).transposed()
    upper_aim=rest_upper.rotation_difference(upper).to_matrix()
    shoulder_frame=upper_aim.to_quaternion().slerp(upper_hinge.to_quaternion(),.43).to_matrix()

    # Rotate toward the established wrist fit down the forearm. At the
    # elbow there is no axial rotation relative to the upper-arm frame.
    transport=forearm.rotation_difference(hand_axis).to_matrix()
    cuff_aim=rest_forearm.rotation_difference(hand_axis).to_matrix()
    reference=transport @ normal
    radial=cuff_aim @ source_normal
    twist=math.atan2(hand_axis.dot(reference.cross(radial)),reference.dot(radial))
    twist=math.radians(max(-72,min(72,math.degrees(twist))))
    distal_frame=Matrix.Rotation(twist*.58,3,forearm) @ lower_hinge
    cuff_frame=Matrix.Rotation(twist,3,hand_axis) @ transport @ lower_hinge
    return (shoulder_frame,upper_hinge,lower_hinge,distal_frame),cuff_frame

def shape_elbow_seam(side,elbow,rest_upper,rest_forearm,upper,forearm):
    # Offset the cloth centerline into a circle tangent to the two rigid
    # shafts. The rounded inner crease has space to bend without folding
    # back through the opposite sleeve surface.
    source_normal=rest_upper.cross(rest_forearm).normalized()
    normal=upper.cross(forearm).normalized()
    bend=upper.angle(forearm)
    tangent=math.tan(bend*.5)
    retreat=min(.063*tangent,.176)
    radius=retreat/max(tangent,1e-5)
    start=elbow-upper*retreat
    center=start+normal.cross(upper)*radius
    for index,station in enumerate(seam_stations):
        source_direction=rest_upper if station<0 else rest_forearm
        if abs(station)<retreat:
            turn=Matrix.Rotation(bend*(station+retreat)/(2*retreat),3,normal)
            direction=turn @ upper
            origin=center+turn @ (start-center)
        else:
            direction=upper if station<0 else forearm
            origin=elbow+direction*station
        rotation=hinge_frame(direction,normal) @ hinge_frame(source_direction,source_normal).transposed()
        segment(seam_name(side,index),origin,origin+direction,rotation)

def elbow(s,t,l1,l2,pole):
    delta=t-s;d=delta.length;axis=delta.normalized()
    a=(l1*l1-l2*l2+d*d)/(2*d);v=Vector(pole);v=(v-axis*v.dot(axis)).normalized()
    return s+axis*a+v*math.sqrt(max(0,l1*l1-a*a))

def smooth(x):
    x=max(0,min(1,x)); return x*x*(3-2*x)

def mount(hand,angle):
    return Matrix.Translation(center) @ Matrix.Rotation(math.radians(angle),4,'Y') @ Matrix.Translation(-center) @ neutral[hand.name]

def blend(a,b,t):
    pa,qa,sa=a.decompose(); pb,qb,sb=b.decompose()
    return Matrix.LocRotScale(pa.lerp(pb,t),qa.slerp(qb,t),sa.lerp(sb,t))

# Begin before the compact-wheel forearms collide, at the earlier of
# the tested transfers that preserves the opposing supporting grip.
release = 123. if compact_grip else 160.
takeover = 169. if compact_grip else 187.
free_wrist_alignment = .70

def landing(hand,angle,offset,clearance=0,approach=0):
    pose_angle=angle-offset
    m=mount(hand,pose_angle)
    # The compact grips are offset vertically from the shaft. Correct the
    # mirrored height when that hand takes the opposite handle.
    opposite_height=-2*grip_height if compact_grip and offset==180 else 0
    clearance_distance=(-.062 if offset==180 else .040) if compact_grip else .075
    m.translation+=Matrix.Rotation(math.radians(pose_angle),3,'Y') @ Vector((0,0,opposite_height-clearance_distance*clearance))
    if approach:
        if offset==360:
            approach*=.82
        outward=Vector((m.translation.x-center.x,0,m.translation.z-center.z)).normalized()
        m.translation+=outward*(.021*approach)
        m.translation.y-=.016*approach
    return m

def legacy_grasp(hand,angle):
    # Each transfer lands on the opposite handle. Keep one supporting hand
    # anchored while the other crosses, and return to the original grips
    # before the steering angle wraps at a full turn.
    leading=hand==right
    windows=((release,takeover),(270.,303.)) if leading else ((takeover,222.),(303.,342.))
    offset=0.
    last_landing=None
    for start,end in windows:
        if angle<=start:
            break
        if angle<end:
            u=(angle-start)/(end-start)
            lift=math.sin(math.pi*u)**2
            progress=smooth(u)
            start_pose=landing(hand,angle,offset)
            end_pose=landing(hand,angle,offset+180,1 if leading else 0)
            # Select a fixed turn direction. A shortest-path slerp between
            # antipodal handle rotations can reverse direction between samples.
            m=mount(hand,angle-offset-180*progress)
            m.translation=start_pose.translation.lerp(end_pose.translation,progress)
            # Pass the leading glove below the supporting forearm and keep
            # the following glove higher as it leaves the shared handle.
            m.translation+=Vector((.020 if leading else -.020,-.075,-.032 if leading else .035))*lift
            return m,.8*lift,False,0
        offset+=180
        last_landing=end
    clearance=1-smooth((angle-last_landing)/18) if leading and last_landing is not None else 0
    return landing(hand,angle,offset,clearance),0,True,0

def around_rim(start,end,progress,extra,direction):
    a=start-center
    b=end-center
    aa=math.atan2(a.z,a.x)
    ba=math.atan2(b.z,b.x)
    da=direction*((direction*(ba-aa))%math.tau)
    ray=aa+da*progress
    r=math.hypot(a.x,a.z)*(1-progress)+math.hypot(b.x,b.z)*progress+extra
    p=start.lerp(end,progress)
    return Vector((center.x+r*math.cos(ray),p.y,center.z+r*math.sin(ray)))

def compact_grasp(hand,angle):
    # The compact handles do not accommodate two closed palms at once.
    # Approach from outside the rim while the supporting fingers peel away.
    # The fingertips overlap the transfer briefly before the new grip closes.
    leading=hand==right
    windows=((release,takeover),(250.,312.)) if leading else ((155.,208.),(304.,352.))
    offset=0.
    last_landing=None
    upcoming=None
    for start,end in windows:
        if angle<=start:
            upcoming=start
            break
        if angle<end:
            u=(angle-start)/(end-start)
            lift=math.sin(math.pi*u)**2
            edge=.22
            # Ease into and out of the transfer, with near-uniform speed
            # throughout the central arc rather than a mid-sweep acceleration.
            if u<edge:
                progress=u*u/(2*edge*(1-edge))
            elif u>1-edge:
                progress=1-(1-u)**2/(2*edge*(1-edge))
            else:
                progress=(u-edge/2)/(1-edge)
            start_pose=landing(hand,angle,offset, -.35 if not leading else 0)
            end_pose=landing(hand,angle,offset+180,1 if leading else 0,1 if leading else 0)
            # Select a fixed turn direction. A shortest-path slerp between
            # antipodal handle rotations can reverse direction between samples.
            m=mount(hand,angle-offset-180*progress)
            chord=start_pose.translation.lerp(end_pose.translation,progress)
            orbit=around_rim(start_pose.translation,end_pose.translation,progress,(.036 if leading else .016)*lift,1)
            m.translation=chord.lerp(orbit,.85 if leading else .32)
            # Pass below the supporting arm, then approach from outside
            # the handle with a shallow lift clear of the controls.
            m.translation+=Vector((.044 if leading else -.025,-.026,.042 if leading else .045))*lift
            if leading:
                if offset==0 and u>.50:
                    # Leave room for the outgoing fingers, then settle onto
                    # the grip as that hand peels away.
                    approach_clearance=.038*math.sin(math.pi*(u-.50)/.50)**2
                    outward=Vector((m.translation.x-center.x,0,m.translation.z-center.z)).normalized()
                    m.translation+=outward*approach_clearance
                opening=.34*smooth(u/.24)*(1-.32*smooth((u-.68)/.32))
            else:
                opening=.26*(1-smooth(u))+.24*lift
            touching=(u>.90 and offset==0) if leading else u<.21
            return m,opening,touching,lift
        offset+=180
        last_landing=end
    if leading and last_landing is not None:
        arrival=1-smooth((angle-last_landing-2)/12)
        clearance=1-smooth((angle-last_landing-9)/20)
        return landing(hand,angle,offset,clearance,arrival),.34*(1-.32)*arrival,True,0
    if not leading and upcoming is not None:
        clearance=-.35*smooth((angle-upcoming+24)/24)
        opening=.26*smooth((angle-upcoming+10)/10)
        return landing(hand,angle,offset,clearance),opening,True,0
    return landing(hand,angle,offset),0,True,0


def elbow_samples(arm):
    sh,elbow,wrist,hand_axis,free=arm.shoulder,arm.elbow,arm.wrist,arm.axis,arm.flight
    reach=(wrist-sh).normalized()
    center=sh+reach*(elbow-sh).dot(reach)
    radial=elbow-center
    tangent=reach.cross(radial)
    angles=np.r_[np.linspace(-math.pi,math.pi,81)[1:-1],0.]
    posed=np.asarray(center)+np.cos(angles)[:,None]*np.asarray(radial)+np.sin(angles)[:,None]*np.asarray(tangent)
    forearms=np.asarray(wrist)-posed
    front=forearms@np.asarray(hand_axis)
    cosine=front/np.linalg.norm(forearms,axis=1)
    # Relaxed wrists can be aligned more with the forearm in flight.
    allowed=math.radians(45.05)/(1-free_wrist_alignment*free)
    side_bend=np.arctan2(forearms@np.asarray(arm.width_axis),front)*(1-free_wrist_alignment*free)
    lateral_excess=np.maximum(np.abs(side_bend)-math.radians(30),0.)
    return posed,angles,cosine>=math.cos(min(allowed,math.pi/2)),lateral_excess

def glove_samples(arm,elbows):
    # Use the same forearm alignment as the free-hand skin. Held gloves
    # stay at their authored contact while the elbow candidates vary.
    wrist=np.asarray(arm.wrist)
    offsets=np.asarray(arm.glove_points)-wrist
    forward=wrist-elbows
    forward/=np.linalg.norm(forward,axis=1)[:,None]
    hand_axis=np.asarray(arm.axis)
    pivots=np.cross(hand_axis,forward)
    pivot_lengths=np.linalg.norm(pivots,axis=1)
    pivots/=np.maximum(pivot_lengths,1e-7)[:,None]
    turn=free_wrist_alignment*arm.flight*np.arctan2(pivot_lengths,forward@hand_axis)
    sine=np.sin(turn)[:,None,None]
    cosine=np.cos(turn)[:,None,None]
    projected=(pivots@offsets.T)[:,:,None]*pivots[:,None,:]
    return wrist+offsets[None]*cosine+np.cross(pivots[:,None,:],offsets[None])*sine+projected*(1-cosine)

def articulated_elbows(chains,torso,last):
    # Sample each elbow's fixed-length circle and evaluate both arms together.
    elbow_sets=[elbow_samples(arm) for arm in chains]
    radii=np.array([.051,.050,.049,.049,.048,.047,.044,.040,.037,.034,.028,
                    .031,.016,.016,.014,.014,.013,.012])
    sample=np.array([.45,.58,.72,.86,1])
    fore=np.array([.12,.30,.49,.67,.84,1])
    arms=[]
    chest_cost=[]
    chest_clear=[]
    inverse=torso.inverted()
    rotation=np.array(inverse.to_3x3())
    shift=np.array(inverse.translation)
    # Approximate the clothed chest in its rest frame. Exclude the first
    # 45% of the upper arm so the shoulder seam can stay attached.
    chest_center=np.array([0,.045,.329])
    chest_radii=np.array([.174,.154,.201])
    for arm,(elbows,_,_,_) in zip(chains,elbow_sets):
        sh,wr=np.asarray(arm.shoulder),np.asarray(arm.wrist)
        forearm=elbows[:,None]+(wr-elbows[:,None])*fore[None,:,None]
        cuff=wr-np.asarray(arm.axis)*(arm.lower_length*(1-fore[:,None]))
        # The distal sleeve blends toward the glove wrist joint. Its center
        # is displaced from a straight elbow-wrist line during strong bends.
        cuff_blend=np.array([0.,0.,0.,.21,1.,1.])[None,:,None]
        forearm=forearm*(1-cuff_blend)+cuff[None]*cuff_blend
        vertices=np.concatenate((sh+(elbows[:,None]-sh)*sample[None,:,None],
                                 forearm,
                                 glove_samples(arm,elbows)),axis=1)
        arms.append(vertices)
        chest=vertices@rotation.T+shift-chest_center
        expanded=chest_radii+radii[None,:,None]
        distance=(np.linalg.norm(chest/expanded,axis=-1)-1)*.15
        chest_cost.append((np.minimum(distance,0.)**2).sum(axis=1))
        chest_clear.append((distance>=0).all(axis=1))
    gap=np.linalg.norm(arms[0][:,None,:,None,:]-arms[1][None,:,None,:,:],axis=-1)-radii[None,None,:,None]-radii[None,None,None,:]
    collision=(np.minimum(gap,0.)**2).sum(axis=(2,3))
    cost=.002*(elbow_sets[0][1][:,None]**2+elbow_sets[1][1][None,:]**2)
    cost+=8*(chest_cost[0][:,None]+chest_cost[1][None,:])+3*collision
    cost+=.05*(elbow_sets[0][3][:,None]**2+elbow_sets[1][3][None,:]**2)
    wrist_clear=elbow_sets[0][2][:,None]&elbow_sets[1][2][None,:]
    collision_clear=(gap>=0).all(axis=(2,3))&chest_clear[0][:,None]&chest_clear[1][None,:]
    feasible=collision_clear&wrist_clear
    cost=np.where(wrist_clear,cost,1e3+cost)
    if last is not None:
        # Cost changes in position from the previous 3-degree sample before
        # taking a different bend branch, especially near full extension.
        travel=[np.linalg.norm(p[0]-np.asarray(e),axis=1) for p,e in zip(elbow_sets,last)]
        cost+=1.5*(travel[0][:,None]**2+travel[1][None,:]**2)
        cost+=50*(np.maximum(travel[0][:,None]-.055,0.)**2+np.maximum(travel[1][None,:]-.055,0.)**2)
        feasible&=(travel[0][:,None]<=.055)&(travel[1][None,:]<=.055)
    # Prefer a separate pair of limbs wherever one is reachable without
    # breaking the wrist or moving the elbow abruptly to another branch.
    if feasible.any():
        cost=np.where(feasible,cost,np.inf)
    indices=np.unravel_index(cost.argmin(),cost.shape)
    return [Vector(p[0][i]) for i,p in zip(indices,elbow_sets)]

class ArmPose(NamedTuple):
    hand: object
    side: str
    held: bool
    shoulder: Vector
    elbow: Vector
    wrist: Vector
    axis: Vector
    width_axis: Vector
    glove_points: tuple
    original_elbow: Vector
    original_wrist: Vector
    upper_length: float
    lower_length: float
    palm_roll: float
    finger_opening: float
    flight: float

def upper_body_motion(angle):
    steering=abs(angle)
    tilt=smooth((steering-72)/82)*(1-smooth((steering-180)/48))
    leaning=math.copysign(tilt,angle)
    yaw=12-24*smooth((steering-142)/33)
    pivot=point('spine02')
    return (Matrix.Translation(pivot) @ Matrix.Rotation(math.radians(-4*tilt),4,'X')
            @ Matrix.Rotation(math.radians(14*leaning),4,'Y')
            @ Matrix.Rotation(math.radians(yaw*leaning),4,'Z') @ Matrix.Translation(-pivot))

def palm_width_axis(hand,longitudinal):
    width=hand.data.bones['finger_index_0_r'].head_local-hand.data.bones['finger_pinky_0_r'].head_local
    width=body.matrix_world.inverted().to_3x3() @ hand.matrix_world.to_3x3() @ width
    return (width-longitudinal*width.dot(longitudinal)).normalized()

def glove_points(hand,wrist):
    to_body=body.matrix_world.inverted() @ hand.matrix_world
    joints=tuple(to_body @ hand.pose.bones[f'finger_{finger}_{bone}_r'].head
                 for bone in (0,1) for finger in ('index','middle','pinky'))
    return (wrist.lerp(joints[1],.56),*joints)

def settle_grip_wrist(arm,selected):
    # Score the wrist relative to the chosen elbow, not the initial elbow
    # pole, then relief around the fixed palm to stay on the handle.
    fore=(arm.wrist-selected).normalized()
    normal=arm.axis.cross(arm.width_axis)
    side=math.atan2(fore.dot(arm.width_axis),fore.dot(arm.axis))
    pitch=math.atan2(fore.dot(normal),fore.dot(arm.axis))
    side_limit=math.radians(30)
    pitch_limit=math.radians(37)
    side=max(-side_limit,min(side_limit,side))
    pitch=max(-pitch_limit,min(pitch_limit,pitch))
    desired=(arm.axis+arm.width_axis*math.tan(side)+normal*math.tan(pitch)).normalized()
    blend_out=1-smooth(arm.flight/.20)
    radians=blend_out*min(desired.angle(fore),math.radians(36)-arm.palm_roll)
    if radians<math.radians(.2):return arm,selected
    axis=body.matrix_world.to_3x3() @ desired.cross(fore).normalized()
    hand=arm.hand
    pivot=hand.matrix_world @ hand.pose.bones['finger_middle_0_r'].head
    turn=Matrix.Rotation(radians,4,axis)
    previous=hand.matrix_world.copy()
    hand.matrix_world=Matrix.Translation(pivot) @ turn @ Matrix.Translation(-pivot) @ previous
    bpy.context.view_layer.update()
    wrist=body.matrix_world.inverted() @ hand.matrix_world @ hand.pose.bones['wrist_r'].head
    hand_axis=body.matrix_world.inverted().to_3x3() @ hand.matrix_world.to_3x3() @ (
        hand.data.bones['finger_middle_0_r'].head_local-hand.data.bones['wrist_r'].head_local)
    hand_axis.normalize()
    if (wrist-arm.shoulder).length+1e-5>=arm.upper_length+arm.lower_length:
        hand.matrix_world=previous
        bpy.context.view_layer.update()
        return arm,selected
    new_elbow=elbow(arm.shoulder,wrist,arm.upper_length,arm.lower_length,selected-arm.shoulder)
    if hand_axis.angle(wrist-new_elbow)>math.radians(45.05):
        hand.matrix_world=previous
        bpy.context.view_layer.update()
        return arm,selected
    return arm._replace(wrist=wrist,axis=hand_axis,width_axis=palm_width_axis(hand,hand_axis),
                        palm_roll=arm.palm_roll+radians),new_elbow

def pose(native_angle,previous_elbows=None):
    # Blender +Y rotation maps to native -Z, so native CCW reverses it.
    angle=-native_angle
    diagnostics=[]
    cuff_axes=[]
    chains=[]
    steering=abs(angle)
    grasp=compact_grasp if compact_grip else legacy_grasp
    torso=upper_body_motion(angle) if compact_grip else Matrix.Identity(4)
    if compact_grip:
        spine=body.pose.bones['spine02']
        spine.matrix=torso @ spine.bone.matrix_local
        bpy.context.view_layer.update()
    for hand,side,sign in [(right,'L',1),(left,'R',-1)]:
        releasing=(hand==right) != (angle<0)
        shoulder_shift=Vector((0,0,0))
        if compact_grip:
            # Let the shoulder blade slide forward as that arm reaches across.
            # Move the whole shoulder chain, keeping the seam with the torso.
            protraction=smooth((steering-112)/48)*(1-smooth((steering-213)/39))
            protraction+=smooth((steering-262)/29)*(1-smooth((steering-312)/32))
            travel=protraction*(.24 if releasing else 1)
            shoulder_shift=Vector((sign*.012,.055,.014))*travel
            for name,weight in [('clavicle',.42),('shoulder01',1)]:
                bone=body.pose.bones[name+'.'+side]
                frame=torso @ bone.bone.matrix_local
                frame.translation+=shoulder_shift*weight
                bone.matrix=frame
                bpy.context.view_layer.update()
        if angle<0:
            other=left if hand==right else right
            matrix,opening,held,flight=grasp(other,-angle)
            matrix=mirror @ matrix
        else:matrix,opening,held,flight=grasp(hand,angle)
        hand.matrix_world=matrix
        for p in hand.pose.bones:
            if p.name.startswith('finger_') and p.name in rest:
                p.matrix_basis=blend(grips[hand.name][p.name],Matrix(rest[p.name]),opening)
        bpy.context.view_layer.update()
        wrist=body.matrix_world.inverted() @ hand.matrix_world @ hand.pose.bones['wrist_r'].head
        sh=point('upperarm01.'+side); oldel=point('lowerarm01.'+side); oldwr=point('wrist.'+side)
        l1=(oldel-sh).length; l2=(oldwr-oldel).length
        sh=(torso @ sh)+shoulder_shift
        handaxis=(hand.matrix_world.to_3x3() @ (hand.data.bones['finger_middle_0_r'].head_local-hand.data.bones['wrist_r'].head_local)).normalized()
        handaxis=(body.matrix_world.inverted().to_3x3() @ handaxis).normalized()
        if compact_grip:
            crossing=smooth((steering-78)/70)*(1-smooth((steering-171)/35))
            clearance_swivel=-28
        else:
            crossing=smooth((steering-95)/30)*(1-smooth((steering-171)/22))
            clearance_swivel=85+20*(1-smooth((steering-125)/22))
        swivel=math.radians(sign*clearance_swivel*crossing*(.15 if releasing else 1))
        pole=Matrix.Rotation(swivel,3,(wrist-sh).normalized()) @ Vector((sign*(.5+.3*flight),-.1+.75*flight,-1))
        e=elbow(sh,wrist,l1,l2,pole)
        # Keep the anatomical finger pose and palm contact anchor. A bounded
        # root roll relieves wrist flexion without lifting elbows across the
        # wheel or changing when the hand releases. Re-solve reachable wrists.
        palm_anchor=hand.matrix_world @ hand.pose.bones['finger_middle_0_r'].head
        adjusted=0.
        crossing_relief=10*crossing if compact_grip else 0
        roll_limit=24+crossing_relief if held else 35
        for _ in range(5 if compact_grip else 3):
            forearm=(wrist-e).normalized();flex=handaxis.angle(forearm)
            excess=flex-math.radians(45-crossing_relief)
            if compact_grip:
                width_axis=palm_width_axis(hand,handaxis)
                side_bend=math.atan2(forearm.dot(width_axis),forearm.dot(handaxis))
                excess=max(excess,abs(side_bend)-math.radians(30))
            correction=min(max(0.,excess),math.radians(roll_limit)-adjusted)
            if correction<1e-5:break
            rotation_axis=body.matrix_world.to_3x3() @ handaxis.cross(forearm).normalized()
            rotation=Matrix.Rotation(correction,4,rotation_axis)
            hand.matrix_world=Matrix.Translation(palm_anchor) @ rotation @ Matrix.Translation(-palm_anchor) @ hand.matrix_world
            adjusted+=correction;bpy.context.view_layer.update()
            wrist=body.matrix_world.inverted() @ hand.matrix_world @ hand.pose.bones['wrist_r'].head
            handaxis=(body.matrix_world.inverted().to_3x3() @ hand.matrix_world.to_3x3() @ (hand.data.bones['finger_middle_0_r'].head_local-hand.data.bones['wrist_r'].head_local)).normalized()
            e=elbow(sh,wrist,l1,l2,pole)
        width_axis=palm_width_axis(hand,handaxis)
        glove=glove_points(hand,wrist) if compact_grip else ()
        chains.append(ArmPose(hand,side,held,sh,e,wrist,handaxis,width_axis,glove,oldel,oldwr,l1,l2,adjusted,opening,flight))
    elbows=articulated_elbows(chains,torso,previous_elbows) if compact_grip else [a.elbow for a in chains]
    if compact_grip:
        settled=[settle_grip_wrist(a,e) if a.flight<.20 else (a,e)
                 for a,e in zip(chains,elbows)]
        chains,elbows=zip(*settled)
    for arm,e in zip(chains,elbows):
        hand,side=arm.hand,arm.side
        sh,wrist,handaxis=arm.shoulder,arm.wrist,arm.axis
        oldel,oldwr=arm.original_elbow,arm.original_wrist
        l1,l2=arm.upper_length,arm.lower_length
        if arm.flight:
            # Once the fingers have lifted, relax wrist bending around the
            # wrist itself while preserving the planned wrist trajectory.
            forearm=(wrist-e).normalized()
            aim=handaxis.angle(forearm)
            rotation_axis=body.matrix_world.to_3x3() @ handaxis.cross(forearm).normalized()
            turn=Matrix.Rotation(free_wrist_alignment*arm.flight*aim,4,rotation_axis)
            wrist_world=body.matrix_world @ wrist
            hand.matrix_world=Matrix.Translation(wrist_world) @ turn @ Matrix.Translation(-wrist_world) @ hand.matrix_world
            bpy.context.view_layer.update()
        u=sh.lerp(e,(point('upperarm02.'+side)-point('upperarm01.'+side)).length/l1)
        lo=e.lerp(wrist,(point('lowerarm02.'+side)-oldel).length/l2)
        # Distal cloth follows the actual glove cuff axis, with the wrist
        # transition blended by sleeve weights. Keep the authored hand pose.
        handaxis=(hand.matrix_world.to_3x3() @ (hand.data.bones['finger_middle_0_r'].head_local-hand.data.bones['wrist_r'].head_local)).normalized()
        handaxis=(body.matrix_world.inverted().to_3x3() @ handaxis).normalized()
        rest_upper=(oldel-point('upperarm01.'+side)).normalized()
        rest_forearm=(oldwr-oldel).normalized()
        if compact_grip:
            rotations,rotation=connected_arm_rotations(rest_upper,rest_forearm,(e-sh).normalized(),(wrist-e).normalized(),handaxis)
        else:
            rotations=(None,)*4
            rotation=(oldwr-oldel).rotation_difference(handaxis).to_matrix()
        segments=(('upperarm01',sh,u),('upperarm02',u,e),('lowerarm01',e,lo),('lowerarm02',lo,wrist))
        for (bone,a,b),segment_rotation in zip(segments,rotations):
            segment(bone+'.'+side,a,b,segment_rotation)
        hinge_error=0.
        if compact_grip:
            rest_hinge=rest_upper.cross(rest_forearm).normalized()
            shape_elbow_seam(side,e,rest_upper,rest_forearm,(e-sh).normalized(),(wrist-e).normalized())
            normals=[]
            for name in ('upperarm02','lowerarm01'):
                joint=body.pose.bones[name+'.'+side]
                deformation=joint.matrix.to_3x3() @ joint.bone.matrix_local.to_3x3().inverted()
                normals.append((deformation @ rest_hinge).normalized())
            upper_normal,lower_normal=normals
            hinge_error=math.degrees(math.atan2(upper_normal.cross(lower_normal).length,upper_normal.dot(lower_normal)))
            assert hinge_error<.10,(model,native_angle,side,hinge_error)
        wrist_matrix=(rotation @ body.data.bones['wrist.'+side].matrix_local.to_3x3()).to_4x4()
        wrist_matrix.translation=wrist
        body.pose.bones['wrist.'+side].matrix=wrist_matrix
        bpy.context.view_layer.update()
        # Runtime fit must measure the actual glove's longitudinal axis.
        # The cloth wrist bone has a distinct rest axis for sleeve skinning.
        cuff_axes.append(conversion @ body.matrix_world @ (wrist+handaxis*.05))
        forearm=(wrist-e).normalized()
        hand_width=palm_width_axis(hand,handaxis)
        phase='free'
        if arm.held:
            phase='touch' if arm.finger_opening>1e-4 else 'gripped'
        diagnostics.append({
            'held':arm.held,
            'contactPhase':phase,
            'reachExcessMm':max(0,(wrist-sh).length-l1-l2)*1000,
            'wristFlexDegrees':math.degrees(handaxis.angle(forearm)),
            'wristSideBendDegrees':math.degrees(math.atan2(forearm.dot(hand_width),forearm.dot(handaxis))),
            'elbowHingeAxisErrorDegrees':hinge_error,
            'wristSagittalBendDegrees':math.degrees(math.atan2(forearm.dot(handaxis.cross(hand_width)),forearm.dot(handaxis))),
            'palmAnchorRollDegrees':math.degrees(arm.palm_roll),
            'palmAnchorPosition':list(hand.matrix_world @ hand.pose.bones['finger_middle_0_r'].head),
            'shoulderPosition':list(body.matrix_world @ sh),
            'elbowPosition':list(body.matrix_world @ e),
            'wristPosition':list(body.matrix_world @ wrist),
        })
    assert any(h['held'] for h in diagnostics)
    assert max(h['reachExcessMm'] for h in diagnostics)<.1, (native_angle, diagnostics)
    assert max(h['wristFlexDegrees'] for h in diagnostics)<45.1, (native_angle, diagnostics)
    bpy.context.view_layer.update()
    return diagnostics,cuff_axes,elbows

# Store mesh coordinates in each source object's undeformed local frame; each
# palette entry includes its fixed mesh-to-rig bind transform and world placement.
objects=[o for o in bpy.data.objects if o.type=='MESH' and
         (o.name.startswith(('Arms -','Torso -','Legs -')) or 'racing glove - Valve' in o.name)]
assert len(objects)==5
vertices=[]; indices=[]; joints=[]; parts=[]
pose(0)
for obj in objects:
    part=0 if 'racing glove' in obj.name else 1 if obj.name.startswith('Arms') else 2 if obj.name.startswith('Torso') else 3
    arm=next(m.object for m in obj.modifiers if m.type=='ARMATURE')
    binding=arm.matrix_world.inverted() @ obj.matrix_world
    # Evaluate subdivision in the undeformed local frame. Blender interpolates
    # deform weights and UVs along with the rest surface.
    modifiers=[(m,m.show_viewport) for m in obj.modifiers if m.type=='ARMATURE']
    for modifier,_ in modifiers: modifier.show_viewport=False
    bpy.context.view_layer.update()
    evaluated=obj.evaluated_get(bpy.context.evaluated_depsgraph_get())
    mesh=bpy.data.meshes.new_from_object(evaluated,preserve_all_data_layers=True,depsgraph=bpy.context.evaluated_depsgraph_get())
    for modifier,visible in modifiers: modifier.show_viewport=visible
    bpy.context.view_layer.update()
    mesh.calc_loop_triangles()
    groups={g.index:g.name for g in obj.vertex_groups}
    weights=[]; local_joints={}
    for vertex in mesh.vertices:
        influence=sorted([(groups[g.group],g.weight) for g in vertex.groups if groups[g.group] in arm.data.bones and g.weight>1e-7],key=lambda p:-p[1])[:4]
        assert influence, (obj.name,vertex.index)
        total=sum(w for _,w in influence)
        for name,_ in influence:
            if name not in local_joints:
                local_joints[name]=len(joints); joints.append((arm,name,binding.copy()))
        joint=[local_joints[name] for name,_ in influence];weight=[w/total for _,w in influence]
        weights.append((joint+[0]*(4-len(joint)),weight+[0.]*(4-len(weight))))
    uv=mesh.uv_layers.active
    cache={};start=len(indices)
    for tri in mesh.loop_triangles:
        for li in tri.loops:
            vi=mesh.loops[li].vertex_index;v=mesh.vertices[vi]
            raw=tuple(uv.data[li].uv) if uv else (0.,0.)
            # Separate glove/cloth halves, with an inset to avoid cross-material
            # filtering at their shared edge. No extra runtime texture sample.
            tex=((.5 if part else 0)+(.002+.996*max(0,min(1,raw[0])))*.5,
                 .002+.996*max(0,min(1,raw[1])))
            key=(vi,tex)
            if key not in cache:
                cache[key]=len(vertices);joint,weight=weights[vi]
                vertices.append((*v.co,*v.normal,*tex,float(part),*joint,*weight))
            indices.append(cache[key])
    parts.append({'name':obj.name,'part':part,'firstIndex':start,'indexCount':len(indices)-start})
assert len(joints)<=128,len(joints)
assert len(vertices)<200000

# Palettes only need bone transforms. Disable mesh evaluation during the pose
# sweep to avoid recomputing full-body subdivision ten times per angle.
for obj in objects:
    for modifier in obj.modifiers: modifier.show_viewport=False
bpy.context.view_layer.update()

positions=np.array([v[:3]+(1.,) for v in vertices],dtype=np.float32)
part_ids=np.array([int(v[8]) for v in vertices])
joint_ids=np.array([v[9:13] for v in vertices],dtype=np.uint32)
weights=np.array([v[13:17] for v in vertices],dtype=np.float32)
palettes=[];bounds=[];checks=[];fit_frames=[]
angles=[*range(0,361,3),*range(-3,-361,-3)] if compact_grip else range(-360,361,3)
previous_elbows=None
for angle in angles:
    if angle in (-3,-360,360):
        previous_elbows=None
    diagnostics,cuff_axes,previous_elbows=pose(angle,previous_elbows)
    checks.append({'angle':angle,'hands':diagnostics})
    fit_frames.append([[list(conversion @ body.matrix_world @ body.pose.bones[name+'.'+side].head)
                        for name in ['upperarm01','lowerarm01','wrist','upperleg01','lowerleg01','foot']]+
                       [list(cuff_axes[i])]
                       for i,side in enumerate(['L','R'])])
    matrices=np.array([list(conversion @ arm.matrix_world @ arm.pose.bones[name].matrix @ arm.data.bones[name].matrix_local.inverted() @ binding)[:3]
                       for arm,name,binding in joints],dtype=np.float32)
    assert np.isfinite(matrices).all()
    deformed=sum(np.einsum('nij,nj->ni',matrices[joint_ids[:,i]],positions)*weights[:,i,None] for i in range(4))
    palettes.append(matrices)
    bounds.append([[*deformed[part_ids==part].min(axis=0),*deformed[part_ids==part].max(axis=0)] for part in range(4)])
    if angle%90==0:print('COOK_POSE',model,angle,flush=True)

if compact_grip:
    order=np.argsort([row['angle'] for row in checks])
    palettes,bounds,checks,fit_frames=[[frames[i] for i in order] for frames in (palettes,bounds,checks,fit_frames)]

# Both steering directions wrap to the neutral arm and hand pose.
for index in [0,240]:assert np.allclose(palettes[index],palettes[120],atol=1e-4)
max_elbow_step=max((Vector(a['elbowPosition'])-Vector(b['elbowPosition'])).length*1000
    for f,g in zip(checks,checks[1:]) for a,b in zip(f['hands'],g['hands']))
assert max_elbow_step<(65. if compact_grip else 100.),max_elbow_step
neutral_palms=[Vector(h['palmAnchorPosition']) for h in checks[120]['hands']]
for row in checks:
    if abs(row['angle'])>release:
        continue
    unsteer=Matrix.Rotation(math.radians(row['angle']),3,'Y')
    for ref,hand in zip(neutral_palms,row['hands']):
        held_palm=center+unsteer @ (Vector(hand['palmAnchorPosition'])-center)
        assert (held_palm-ref).length<.0002, (model,row['angle'],held_palm,ref)

image=bpy.data.images.get('vr_glove_color_red.jpg')
assert image and image.size[:]==(1024,1024)
rgba=np.empty(1024*1024*4,dtype=np.float32);image.pixels.foreach_get(rgba)
# Blender loads byte color images as their stored sRGB values; GPU SRV performs decode.
glove_color=np.clip(np.round(rgba*255),0,255).astype(np.uint8).reshape(1024,1024,4)
cloth_color,cloth_normal=cloth_maps()
pixels=np.concatenate((glove_color,cloth_color),axis=1).tobytes()
format_version=6 if compact_grip else 5
data=bytearray(struct.pack('<8s7I',b'AGDRVR1\0',format_version,len(vertices),len(indices),len(joints),len(palettes),2048,1024))
for v in vertices:data.extend(struct.pack('<9f4I4f',*v))
data.extend(np.asarray(indices,dtype='<u4').tobytes())
data.extend(np.asarray(palettes,dtype='<f4').tobytes())
data.extend(np.asarray(bounds,dtype='<f4').tobytes())
# Runtime calibration works on rigid anatomical segments in metres. Keep the
# existing authored skinning, grip choreography and texture layout unchanged.
pelvis=conversion @ body.matrix_world @ body.pose.bones['spine05'].head
upper_lengths=[(point('lowerarm01.'+side)-point('upperarm01.'+side)).length for side in ['L','R']]
lower_lengths=[(point('wrist.'+side)-point('lowerarm01.'+side)).length for side in ['L','R']]
data.extend(struct.pack('<8f',width,*pelvis,*upper_lengths,*lower_lengths))
def fit_role(arm,name):
    if arm==right:return 1
    if arm==left:return 2
    side=1 if name.endswith('.R') else 0
    if name.startswith('elbowSeam'):return 15+side
    for prefix,role in [('upperarm',3),('lowerarm',5),('wrist.',7),('upperleg',9),('lowerleg',11),('foot.',13),('toe',13)]:
        if name.startswith(prefix):return role+side
    return 0
data.extend(np.asarray([fit_role(arm,name) for arm,name,_ in joints],dtype='<u4').tobytes())
data.extend(np.asarray(fit_frames,dtype='<f4').tobytes())
data.extend(pixels)
normal=bpy.data.images.get('vr_glove_normal.png')
assert normal and normal.size[:]==(1024,1024)
normal_pixels=np.empty(1024*1024*4,dtype=np.float32);normal.pixels.foreach_get(normal_pixels)
glove_normal=np.clip(np.round(normal_pixels*255),0,255).astype(np.uint8).reshape(1024,1024,4)
data.extend(np.concatenate((glove_normal,cloth_normal),axis=1).tobytes())
args.output.mkdir(parents=True,exist_ok=True)
name=model+'.agd'
staged=args.output/(name+'.tmp');staged.write_bytes(data);staged.replace(args.output/name)
manifest={'file':name,'bytes':len(data),'sha256':hashlib.sha256(data).hexdigest(),
          'format':format_version,'vertices':len(vertices),'triangles':len(indices)//3,'joints':len(joints),'frames':len(palettes),
          'authoredWidthMeters':width,'calibration':'rigid two-bone arms; independent metric seated body',
          'releaseAngleDegrees':release,'takeoverAngleDegrees':takeover,'parts':parts,
          'maxReachExcessMm':max(h['reachExcessMm'] for f in checks for h in f['hands']),
          'maxWristFlexDegrees':max(h['wristFlexDegrees'] for f in checks for h in f['hands']),
          'maxWristSideBendDegrees':max(abs(h['wristSideBendDegrees']) for f in checks for h in f['hands']),
          'maxWristSagittalBendDegrees':max(abs(h['wristSagittalBendDegrees']) for f in checks for h in f['hands']),
          'maxNeighbourElbowStepMm':max_elbow_step,
          'palmAnchorRootRollLimitDegrees':36 if compact_grip else 24,'freeHandPalmRollLimitDegrees':36 if compact_grip else 35,
          'upperArmLengthsMeters':upper_lengths,'forearmLengthsMeters':lower_lengths}
if compact_grip:
    manifest['maxElbowHingeAxisErrorDegrees']=max(h['elbowHingeAxisErrorDegrees'] for f in checks for h in f['hands'])
(args.output/(model+'.driver.json')).write_text(json.dumps(manifest,indent=2)+'\n')
(args.output/(model+'.checks.json')).write_text(json.dumps(checks))
print('COOK_DONE',json.dumps(manifest),flush=True)
