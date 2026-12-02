package top.ceroxe.rt.renderer.rtxpt;

import java.util.*;
import java.util.function.BiConsumer;

/** Copy-on-write AVL index. An edit generation can rewrite nodes only until they are shared. */
class RtxptPersistentMap<V> extends AbstractMap<Long,V> {
    private static final class Node<V> {
        final Object owner;
        final long key;
        V value;
        Node<V> left,right;
        int height,count;

        Node(Object owner,long key,V value,Node<V> left,Node<V> right) {
            this.owner=owner;
            this.key=key;
            this.value=value;
            this.left=left;
            this.right=right;
            update();
        }

        void update() {
            height=1+Math.max(height(left),height(right));
            count=1+count(left)+count(right);
        }
        private static int height(Node<?> n){return n==null?0:n.height;}
        private static int count(Node<?> n){return n==null?0:n.count;}
    }
    private Node<V> root;
    private Object owner;
    RtxptPersistentMap() { }
    RtxptPersistentMap(RtxptPersistentMap<V> source){
        root=source.root;
        source.owner=null;
    }
    boolean sameSnapshot(RtxptPersistentMap<?> other){return root==other.root;}
    V valueAt(int index){
        Objects.checkIndex(index,size());
        for(var node=root;;){int left=Node.count(node.left);if(index==left)return node.value;
            if(index<left)node=node.left;else{index-=left+1;node=node.right;}}
    }
    /** Visits changed values and removals, skipping shared subtrees even after AVL rotations.
     * The return value counts nodes actually inspected, not the size of either snapshot. */
    long forEachChanged(RtxptPersistentMap<V> before,BiConsumer<Long,V> action){
        if(root==before.root)return 0;
        return changed(root,before,action,false)+changed(before.root,this,action,true);
    }
    private static <V> long changed(Node<V> current,RtxptPersistentMap<V> other,BiConsumer<Long,V> action,boolean removals){
        if(current==null)return 0;
        long inspected=1;var previous=other.root;
        while(previous!=null){inspected++;if(previous.key==current.key)break;
            previous=current.key<previous.key?previous.left:previous.right;}
        if(current==previous)return inspected;
        if(removals){if(previous==null)action.accept(current.key,null);}
        else if(previous==null||current.value!=previous.value)action.accept(current.key,current.value);
        return inspected+changed(current.left,other,action,removals)+changed(current.right,other,action,removals);
    }
    private Node<V> editable(Node<V> n){
        return n.owner==owner?n:new Node<>(owner,n.key,n.value,n.left,n.right);
    }
    private Node<V> rotateLeft(Node<V> n){
        var right=editable(n.right);
        n.right=right.left;
        right.left=n;
        n.update();
        right.update();
        return right;
    }
    private Node<V> rotateRight(Node<V> n){
        var left=editable(n.left);
        n.left=left.right;
        left.right=n;
        n.update();
        left.update();
        return left;
    }
    private Node<V> balance(Node<V> n){
        n.update();
        int b=Node.height(n.left)-Node.height(n.right);
        if(b>1){
            if(Node.height(n.left.left)<Node.height(n.left.right))n.left=rotateLeft(editable(n.left));
            return rotateRight(n);
        }
        if(b< -1){
            if(Node.height(n.right.right)<Node.height(n.right.left))n.right=rotateRight(editable(n.right));
            return rotateLeft(n);
        }
        return n;
    }
    private Node<V> put(Node<V> n,long key,V value){
        if(n==null)return new Node<>(owner,key,value,null,null);
        n=editable(n);
        if(key==n.key){n.value=value;return n;}
        if(key<n.key)n.left=put(n.left,key,value);
        else n.right=put(n.right,key,value);
        return balance(n);
    }
    private Node<V> remove(Node<V> n,long key){
        if(key==n.key){
            if(n.left==null)return n.right;if(n.right==null)return n.left;
            var next=n.right;while(next.left!=null)next=next.left;
            var replacement=new Node<>(owner,next.key,next.value,n.left,n.right);
            replacement.right=remove(n.right,next.key);
            return balance(replacement);
        }
        n=editable(n);
        if(key<n.key)n.left=remove(n.left,key);
        else n.right=remove(n.right,key);
        return balance(n);
    }
    @Override public V get(Object key){
        if(!(key instanceof Long k))return null;
        for(var n=root;n!=null;n=k<n.key?n.left:n.right)if(k==n.key)return n.value;
        return null;
    }
    @Override public boolean containsKey(Object key){return get(key)!=null;}
    @Override public V put(Long key,V value){
        Objects.requireNonNull(key);Objects.requireNonNull(value);
        var old=get(key);
        if(old!=value){
            if(owner==null)owner=new Object();
            root=put(root,key,value);
        }
        return old;
    }
    @Override public V remove(Object key){
        var old=get(key);
        if(old!=null){
            if(owner==null)owner=new Object();
            root=remove(root,((Long)key).longValue());
        }
        return old;
    }
    @Override public void clear(){root=null;}
    @Override public int size(){return Node.count(root);}
    @Override public Set<Entry<Long,V>> entrySet(){
        return new AbstractSet<>() {
            @Override public int size(){return RtxptPersistentMap.this.size();}
            @Override public Iterator<Entry<Long,V>> iterator(){
                // Existing iterators retain their immutable view across edits.
                owner=null;
                return new Iterator<>() {
                    final ArrayDeque<Node<V>> stack=new ArrayDeque<>();
                    {push(root);}
                    private void push(Node<V> n){while(n!=null){stack.push(n);n=n.left;}}
                    public boolean hasNext(){return !stack.isEmpty();}
                    public Entry<Long,V> next(){if(stack.isEmpty())throw new NoSuchElementException();var n=stack.pop();push(n.right);return Map.entry(n.key,n.value);}
                };
            }
        };
    }
}
